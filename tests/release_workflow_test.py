"""Release workflow: every output reference is written, and empty versions fail.

Uses only the Python standard library and stand-ins; nothing is signed or published.
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
WORKFLOW = ROOT / ".github/workflows/release.yml"


def parse_mapping(lines):
    """Parse the plain keys of one job or step, including literal run blocks."""
    data = {}
    content = [line for line in lines if line.strip() and not line.lstrip().startswith("#")]
    if not content:
        return data
    base = len(content[0]) - len(content[0].lstrip())
    i = 0
    while i < len(lines):
        line = lines[i]
        indent = len(line) - len(line.lstrip())
        match = re.match(r"\s*([A-Za-z0-9_-]+):(?:\s+(.*))?$", line)
        i += 1
        if not match or indent != base:
            continue
        key, value = match.group(1), (match.group(2) or "")
        block = []
        while i < len(lines):
            nxt = lines[i]
            if nxt.strip() and len(nxt) - len(nxt.lstrip()) <= base:
                break
            block.append(nxt)
            i += 1
        child = min((len(b) - len(b.lstrip()) for b in block if b.strip()), default=base + 2)
        if value in ("|", "|-", ">", ">-"):
            text = [b[child:] if b.strip() else "" for b in block]
            joined = " ".join(x for x in text if x) if value.startswith(">") else "\n".join(text)
            data[key] = joined.strip("\n") + "\n"
        elif value == "":
            nested = {}
            for b in block:
                m = re.match(r"\s+([A-Za-z0-9_-]+):\s*(.*)$", b)
                if m and len(b) - len(b.lstrip()) == child:
                    nested[m.group(1)] = m.group(2)
            data[key] = nested
        else:
            data[key] = value.strip()
    return data


def sections_of(text):
    sections = {}
    current = None
    in_jobs = False
    for line in text.splitlines():
        if line == "jobs:":
            in_jobs = True
            continue
        if not in_jobs:
            continue
        m = re.match(r"^  ([A-Za-z0-9_-]+):\s*$", line)
        if m:
            current = m.group(1)
            sections[current] = []
        elif current:
            sections[current].append(line)
    return sections


def parse_workflow(text):
    jobs = {}
    for name, chunk in sections_of(text).items():
        if "    steps:" in chunk:
            at = chunk.index("    steps:")
            before, after = chunk[:at], chunk[at + 1:]
        else:
            before, after = chunk, []
        job = parse_mapping(before)
        steps = []
        for line in after:
            if line.startswith("      - "):
                steps.append(["        " + line[8:]])
            elif steps:
                steps[-1].append(line)
        job["steps"] = [parse_mapping(s) for s in steps]
        jobs[name] = job
    return jobs


STEP_REF = re.compile(r"\bsteps\.([A-Za-z0-9_-]+)\.outputs\.([A-Za-z0-9_-]+)")
NEED_REF = re.compile(r"\bneeds\.([A-Za-z0-9_-]+)\.outputs\.([A-Za-z0-9_-]+)")
WRITTEN = re.compile(r'''echo\s+"([A-Za-z0-9_-]+)=.*"\s*>>\s*"?[$]GITHUB_OUTPUT"?''')


def audit(text):
    jobs = parse_workflow(text)
    errors = []
    for name, lines in sections_of(text).items():
        section = "\n".join(line for line in lines if not line.lstrip().startswith("#"))
        job = jobs[name]
        ids = {s["id"]: s for s in job["steps"] if "id" in s}
        for sid, output in STEP_REF.findall(section):
            if sid not in ids:
                errors.append(f"{name}: steps.{sid}.outputs.{output}: no such step")
            elif output not in set(WRITTEN.findall(ids[sid].get("run", ""))):
                errors.append(f"{name}: steps.{sid}.outputs.{output}: step does not write this output")
        needs = [x.strip() for x in job.get("needs", "").strip("[]").split(",") if x.strip()]
        for dep, output in NEED_REF.findall(section):
            if dep not in needs:
                errors.append(f"{name}: needs.{dep}.outputs.{output}: job is not a dependency")
            elif output not in jobs.get(dep, {}).get("outputs", {}):
                errors.append(f"{name}: needs.{dep}.outputs.{output}: no such job output")
    return errors


class ReleaseWorkflow(unittest.TestCase):
    def setUp(self):
        self.text = WORKFLOW.read_text()
        self.jobs = parse_workflow(self.text)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name)
        (self.dir / "build").mkdir()
        (self.dir / "tools").mkdir()
        shutil.copy(ROOT / "CMakeLists.txt", self.dir / "CMakeLists.txt")
        self.version = re.search(r"^\s*VERSION\s+([0-9.]+)",
                                 (ROOT / "CMakeLists.txt").read_text(), re.M).group(1)
        self.log = self.dir / "signed.log"
        (self.dir / "tools/macos_sign_notarize.sh").write_text(
            'echo "$@" >> signed.log\n')
        bindir = self.dir / "bin"
        bindir.mkdir()
        mock = bindir / "mock"
        mock.write_text(
            "#!" + sys.executable + "\n"
            "import hashlib, json, os, sys\n"
            "name = os.path.basename(sys.argv[0])\n"
            "if name == 'shasum':\n"
            "    p = sys.argv[-1]\n"
            "    print(hashlib.sha256(open(p, 'rb').read()).hexdigest() + '  ' + p)\n"
            "else:\n"
            "    with open(os.path.join(os.environ['HOME'], 'external.log'), 'a') as f:\n"
            "        f.write(json.dumps([name] + sys.argv[1:]) + '\\n')\n"
            "    sys.exit(1)\n")
        mock.chmod(0o755)
        for name in ("shasum", "gh", "sudo", "minisign"):
            (bindir / name).symlink_to(mock)
        self.env = {"PATH": str(bindir) + os.pathsep + os.environ.get("PATH", "/usr/bin:/bin"),
                    "HOME": str(self.dir), "LANG": "C"}

    def step(self, job, name):
        for s in self.jobs[job]["steps"]:
            if s.get("name") == name or s.get("id") == name:
                return s
        self.fail(f"No step {name!r} in {job}")

    def run_script(self, step, context=None, env=None):
        context = context or {}

        def replace(m):
            key = m.group(1)
            if key not in context:
                self.fail(f"Unexpected expression: {key}")
            return context[key]

        body = re.sub(r"[$]\{\{\s*(.*?)\s*\}\}", replace, step["run"])
        e = dict(self.env)
        e.update(env or {})
        return subprocess.run(["bash", "-e", "-c", body], cwd=self.dir, env=e,
                              text=True, capture_output=True)

    def gate(self, event):
        context = {}
        output = self.dir / "output"
        for sid in ("meta", "ver"):
            step = self.step("gate", sid)
            output.write_text("")
            r = self.run_script(step, context, {
                "GITHUB_OUTPUT": str(output),
                "GITHUB_EVENT_NAME": event,
                "GITHUB_REF": "refs/heads/example",
                "GITHUB_REF_NAME": "v" + self.version,
                "INPUT_TAG": "",
                "DRY_RUN": "true",
                "GITHUB_REPOSITORY": "example/example",
            })
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            for line in output.read_text().splitlines():
                k, v = line.split("=", 1)
                context[f"steps.{sid}.outputs.{k}"] = v
        result = {}
        for key, expr in self.jobs["gate"]["outputs"].items():
            m = re.fullmatch(r"[$]\{\{\s*(.*?)\s*\}\}", expr)
            self.assertIsNotNone(m)
            result["needs.gate.outputs." + key] = context.get(m.group(1), "")
        return result

    def test_every_output_reference_is_written(self):
        self.assertEqual(audit(self.text), [])

    def test_audit_detects_unwritten_output(self):
        changed = self.text.replace(
            "version: ${{ steps.ver.outputs.version }}",
            "version: ${{ steps.meta.outputs.version }}")
        self.assertNotEqual(changed, self.text)
        self.assertEqual(audit(changed), [
            "gate: steps.meta.outputs.version: step does not write this output"])

    def test_gate_passes_version_for_tags_and_dry_runs(self):
        for event in ("push", "workflow_dispatch"):
            with self.subTest(event=event):
                result = self.gate(event)
                self.assertEqual(result["needs.gate.outputs.version"], self.version)
                self.assertEqual(set(result), {
                    "needs.gate.outputs.ref", "needs.gate.outputs.tag",
                    "needs.gate.outputs.version", "needs.gate.outputs.publish"})
                self.assertTrue(all(result.values()), result)

    def guarded_steps(self):
        return [
            ("linux", "Check version before uploading Linux release artifact"),
            ("macos", "Developer ID sign and notarize the DMG"),
            ("macos", "Checksum"),
            ("macos", "Check version before uploading macOS release artifact"),
        ]

    def test_each_upload_follows_a_version_check(self):
        for job in ("linux", "macos"):
            steps = self.jobs[job]["steps"]
            uploads = [i for i, s in enumerate(steps)
                       if s.get("uses", "").startswith("actions/upload-artifact@")]
            self.assertEqual(len(uploads), 1)
            i = uploads[0]
            self.assertIn("Release version is empty", steps[i - 1].get("run", ""))
            self.assertNotIn("if", steps[i])
            self.assertNotIn("if", steps[i - 1])

    def test_empty_version_stops_signing_checksum_uploads_and_publishing(self):
        dmg = self.dir / "build" / ("retiretier-" + self.version + "-Darwin-arm64.dmg")
        dmg.write_bytes(b"synthetic dmg")
        for job, name in self.guarded_steps():
            with self.subTest(job=job, step=name):
                r = self.run_script(self.step(job, name), {"needs.gate.outputs.version": ""})
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("::error::Release version is empty", r.stdout)
        publish = self.step("publish", "Assemble SHA256SUMS, sign with minisign, and publish GitHub Release")
        for tag in ("", "v"):
            with self.subTest(tag=tag):
                r = self.run_script(publish, env={"TAG": tag})
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("::error::Release version is empty", r.stdout)
        self.assertFalse(self.log.exists())
        self.assertFalse((self.dir / "build/SHA256SUMS.macos").exists())
        self.assertFalse((self.dir / "out").exists())
        self.assertFalse((self.dir / "external.log").exists())

    def test_missing_dmg_stops_before_signing(self):
        sign = self.step("macos", "Developer ID sign and notarize the DMG")
        r = self.run_script(sign, self.gate("push"))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("::error::DMG not found before signing: build/retiretier-"
                      + self.version + "-Darwin-arm64.dmg", r.stdout)
        self.assertFalse(self.log.exists())

    def test_valid_version_signs_and_checksums_the_expected_dmg(self):
        context = self.gate("push")
        filename = "retiretier-" + self.version + "-Darwin-arm64.dmg"
        (self.dir / "build" / filename).write_bytes(b"synthetic dmg")
        for job, name in self.guarded_steps():
            with self.subTest(job=job, step=name):
                r = self.run_script(self.step(job, name), context)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self.log.read_text().splitlines(), ["notarize-dmg build/" + filename])
        self.assertIn(filename, (self.dir / "build/SHA256SUMS.macos").read_text())


if __name__ == "__main__":
    unittest.main()

