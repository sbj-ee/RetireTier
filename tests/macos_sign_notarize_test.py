#!/usr/bin/env python3
"""Apple Developer ID signing tests with stand-ins for the macOS tools."""
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "tools/macos_sign_notarize.sh"
NAMES = [
    "MACOS_CERT_P12_BASE64",
    "MACOS_CERT_PASSWORD",
    "APPLE_TEAM_ID",
    "ASC_KEY_ID",
    "ASC_ISSUER_ID",
    "ASC_KEY_P8_BASE64",
]
SECRET = "c2VjcmV0LXZhbHVl"

MOCK = r"""
import json, os, pathlib, shutil, sys
name = pathlib.Path(sys.argv[0]).name
args = sys.argv[1:]
d = pathlib.Path(os.environ["MOCK_DIR"])
image = d / "image"
app = image / "RetireTier.app"

def record(*items):
    with open(d / "log", "a") as f:
        f.write(json.dumps(items) + "\n")

def fail(stage):
    if os.environ.get("MOCK_FAIL") == stage:
        sys.exit(1)

if name == "file":
    p = pathlib.Path(args[-1])
    data = p.read_text() if p.is_file() else ""
    print(data if data.startswith("Mach-O") else "data")
elif name == "base64":
    import base64
    sys.stdout.buffer.write(base64.b64decode(sys.stdin.buffer.read(), validate=True))
elif name == "security":
    if args[0] == "list-keychains":
        if "-s" not in args:
            print('    "/tmp/example.keychain-db"')
        record("security", *args)
    elif args[0] == "create-keychain":
        pathlib.Path(args[-1]).touch()
        record("security", args[0])
    elif args[0] == "delete-keychain":
        pathlib.Path(args[-1]).unlink(missing_ok=True)
        record("security", args[0])
    elif args[0] == "find-identity":
        print('  1) AAA "Developer ID Application: Example (OTHERTEAM1)"')
        print('  2) BBB "Apple Development: Example (' + os.environ["APPLE_TEAM_ID"] + ')"')
        print('  3) CCC "Developer ID Application: Example (' + os.environ["APPLE_TEAM_ID"] + ')"')
    else:
        record("security", args[0])
elif name == "hdiutil":
    if args[0] == "attach":
        mnt = pathlib.Path(args[args.index("-mountpoint") + 1])
        for p in image.iterdir():
            dest = mnt / p.name
            if p.is_symlink():
                os.symlink(os.readlink(p), dest)
            else:
                shutil.copytree(p, dest, symlinks=True)
    elif args[0] == "detach":
        mnt = pathlib.Path(args[1])
        shutil.rmtree(image)
        image.mkdir()
        for p in mnt.iterdir():
            shutil.move(str(p), str(image / p.name))
    elif args[0] == "convert":
        pathlib.Path(args[args.index("-o") + 1]).write_bytes(b"disk image")
elif name == "ditto":
    if args[0] == "-c":
        pathlib.Path(args[-1]).write_bytes(b"zip")
    else:
        shutil.copytree(args[0], args[1], symlinks=True)
elif name == "codesign":
    if "--verify" in args:
        record("verify", pathlib.Path(args[-1]).name)
        fail("verify")
    else:
        target = args[-1]
        marker = "/RetireTier.app"
        if marker in target:
            target = "RetireTier.app" + target.split(marker, 1)[1]
        else:
            target = pathlib.Path(target).name
        record("sign", target, *args[:-1])
elif name == "xcrun":
    record("xcrun", args[0], args[1])
    if args[:2] == ["notarytool", "submit"]:
        print("  id: example-id")
        print("  status: " + ("Invalid" if os.environ.get("MOCK_FAIL") == "notary" else "Accepted"))
    elif args[0] == "stapler":
        fail("stapler-" + args[1])
elif name == "spctl":
    record("spctl", pathlib.Path(args[-1]).name)
    fail("spctl")
"""


class Signing(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = pathlib.Path(self.tmp.name)
        bindir = self.dir / "bin"
        bindir.mkdir()
        for name in ("file", "base64", "security", "hdiutil", "ditto", "codesign", "xcrun", "spctl"):
            p = bindir / name
            p.write_text("#!" + sys.executable + "\n" + MOCK)
            p.chmod(0o755)
        self.runner = self.dir / "runner"
        self.runner.mkdir()
        self.state = self.runner / "RetireTier-notarize"
        app = self.dir / "image/RetireTier.app"
        self.files = {
            "Contents/MacOS/RetireTier": "Mach-O 64-bit executable arm64",
            "Contents/MacOS/retiretier-cli": "Mach-O 64-bit executable arm64",
            "Contents/Frameworks/libsodium.dylib": "Mach-O 64-bit dynamically linked shared library arm64",
            "Contents/PlugIns/platforms/libqcocoa.dylib": "Mach-O 64-bit dynamically linked shared library arm64",
            "Contents/Frameworks/QtCore.framework/Versions/A/QtCore": "Mach-O 64-bit dynamically linked shared library arm64",
            "Contents/Resources/data.json": "{}",
        }
        for rel, data in self.files.items():
            p = app / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(data)
        os.symlink("A", app / "Contents/Frameworks/QtCore.framework/Versions/Current")
        os.symlink("/Applications", self.dir / "image/Applications")
        self.dmg = self.dir / "retiretier.dmg"
        self.dmg.write_bytes(b"original")
        self.env = {
            "PATH": str(bindir) + os.pathsep + os.environ["PATH"],
            "HOME": str(self.dir),
            "RUNNER_TEMP": str(self.runner),
            "MOCK_DIR": str(self.dir),
        }
        for n in NAMES:
            self.env[n] = SECRET
        self.env["APPLE_TEAM_ID"] = "TESTTEAM01"

    def run_cmd(self, *args, env=None, **extra):
        e = dict(self.env if env is None else env)
        e.update(extra)
        return subprocess.run(["bash", str(SCRIPT), *args], env=e, capture_output=True, text=True, timeout=60)

    def log(self):
        p = self.dir / "log"
        return [json.loads(line) for line in p.read_text().splitlines()] if p.exists() else []

    def assert_no_secrets(self, result):
        self.assertNotIn(SECRET, result.stdout + result.stderr)
        self.assertNotIn("secret-value", result.stdout + result.stderr)

    def test_missing_secrets_fail(self):
        for missing in [[]] + [[n] for n in NAMES] + [NAMES]:
            env = dict(self.env)
            for n in missing:
                env[n] = ""
            for command in ("detect", "setup-keychain") if missing else ("detect",):
                with self.subTest(missing=missing, command=command):
                    r = self.run_cmd(command, env=env)
                    self.assert_no_secrets(r)
                    if missing:
                        self.assertNotEqual(r.returncode, 0)
                        self.assertIn("::error::", r.stdout)
                        for n in NAMES:
                            if n in missing:
                                self.assertIn(n, r.stdout)
                            else:
                                self.assertNotIn(n, r.stdout)
                    else:
                        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse(self.state.exists())

    def test_sign_notarize_and_cleanup(self):
        r = self.run_cmd("setup-keychain")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assert_no_secrets(r)
        self.assertIn("::add-mask::", r.stdout)
        self.assertEqual((self.state / "identity").read_text().strip(), "CCC")
        r = self.run_cmd("notarize-dmg", str(self.dmg))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assert_no_secrets(r)
        log = self.log()
        signs = [x for x in log if x[0] == "sign"]
        expected = [
            "RetireTier.app/Contents/Frameworks/libsodium.dylib",
            "RetireTier.app/Contents/PlugIns/platforms/libqcocoa.dylib",
            "RetireTier.app/Contents/Frameworks/QtCore.framework/Versions/A/QtCore",
            "RetireTier.app/Contents/Frameworks/QtCore.framework",
            "RetireTier.app/Contents/MacOS/retiretier-cli",
            "RetireTier.app",
        ]
        self.assertEqual([x[1] for x in signs], expected + ["retiretier.dmg"])
        for x in signs[:-1]:
            self.assertIn("--timestamp", x)
            self.assertEqual(x[x.index("--options") + 1], "runtime")
            self.assertEqual(x[x.index("--sign") + 1], "CCC")
        for x in signs:
            self.assertNotIn("--deep", x)
            self.assertNotIn("--entitlements", x)
        self.assertIn("--timestamp", signs[-1])
        for action in (
            ["verify", "RetireTier.app"],
            ["verify", "retiretier.dmg"],
            ["xcrun", "notarytool", "submit"],
            ["xcrun", "stapler", "staple"],
            ["xcrun", "stapler", "validate"],
            ["spctl", "RetireTier.app"],
            ["spctl", "retiretier.dmg"],
        ):
            self.assertIn(action, log)
        self.assertEqual(log.count(["xcrun", "notarytool", "submit"]), 2)
        self.assertTrue((self.dir / "image/Applications").is_symlink())
        for _ in range(2):
            r = self.run_cmd("cleanup")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for name in ("RetireTier-signing.keychain-db", "developer-id.p12", "AuthKey.p8", "keychain-pass", "identity"):
            self.assertFalse((self.state / name).exists(), name)
        restored = [x for x in self.log() if x[:2] == ["security", "list-keychains"]][-1]
        self.assertEqual(restored[-1], "/tmp/example.keychain-db")
        self.assertEqual(restored[-2], "-s")

    def test_verification_failures_stop_release(self):
        for stage in ("verify", "notary", "stapler-staple", "stapler-validate", "spctl"):
            with self.subTest(stage=stage):
                self.run_cmd("cleanup")
                r = self.run_cmd("setup-keychain")
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                r = self.run_cmd("notarize-dmg", str(self.dmg), MOCK_FAIL=stage)
                self.assertNotEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertNotIn("Developer ID signing and notarization finished", r.stdout)

    def test_workflow_requires_repository_secrets_before_checksums(self):
        release = (ROOT / ".github/workflows/release.yml").read_text()
        ci = (ROOT / ".github/workflows/ci.yml").read_text()
        gate, rest = release.split("\n  linux:\n", 1)
        macos, publish = rest.split("\n  publish:\n", 1)
        for n in NAMES:
            ref = "secrets." + n
            self.assertIn(ref, gate)
            self.assertIn(ref, macos)
            self.assertNotIn(ref, publish)
            self.assertNotIn(ref, ci)
        self.assertNotIn("environment:", macos)
        markers = [
            "tools/macos_sign_notarize.sh setup-keychain",
            "tools/macos_sign_notarize.sh notarize-dmg",
            "- name: Checksum",
            "- name: Upload macOS release artifact",
            "- name: Remove the temporary signing keychain and key files",
        ]
        positions = [macos.index(m) for m in markers]
        self.assertEqual(positions, sorted(positions))
        self.assertIn("if: always()", macos[positions[-1]:])


if __name__ == "__main__":
    unittest.main()
