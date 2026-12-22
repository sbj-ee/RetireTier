"""tools/ci: the workflows' scripts, with stand-ins for sudo, apt-get and gh."""
import os
import pathlib
import stat
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class Scripts(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = pathlib.Path(self.tmp.name)
        (self.dir / "bin").mkdir()
        self.log = self.dir / "log"
        self.log.touch()

    def tool(self, name, body):
        p = self.dir / "bin" / name
        p.write_text("#!/usr/bin/env bash\n" + body)
        p.chmod(p.stat().st_mode | stat.S_IXUSR)

    def run_script(self, name, *args, **env):
        return subprocess.run(
            ["bash", str(ROOT / "tools/ci" / name), *args], capture_output=True, text=True, timeout=60,
            env={**os.environ, "PATH": f"{self.dir / 'bin'}:{os.environ['PATH']}", "DIR": str(self.dir), **env})


class AptInstall(Scripts):
    def setUp(self):
        super().setUp()
        for d in ("archives", "etc"):
            (self.dir / d).mkdir()
        (self.dir / "etc/apt-mirrors.txt").write_text("http://azure.archive.ubuntu.com/ubuntu/\n")
        self.tool("sudo", 'exec "$@"\n')
        # SLOW downloads hang; the others leave a package in the archives.
        self.tool("apt-get", '''echo "$*" >> "$DIR/log"
case "$*" in
  *--download-only*)
    n=$(grep -c -- --download-only "$DIR/log")
    [ "$n" -le "${SLOW:-0}" ] && exec sleep 30
    touch "$DIR/archives/new_1.deb";;
esac
''')

    def install(self, **env):
        return self.run_script("apt-install.sh", "ninja-build", APT_ARCHIVES=str(self.dir / "archives"),
                               APT_ETC=str(self.dir / "etc"), APT_DOWNLOAD_LIMIT="1", **env)

    def calls(self, what):
        return sum(what in line for line in self.log.read_text().splitlines())

    def test_first_try(self):
        r = self.install()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.calls("--download-only"), 1)
        self.assertEqual(self.log.read_text().splitlines()[-1], "install -y --no-install-recommends ninja-build")
        self.assertIn("azure", (self.dir / "etc/apt-mirrors.txt").read_text())

    def test_slow_download_is_stopped_and_tried_on_another_mirror(self):
        r = self.install(SLOW="1")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.calls("--download-only"), 2)
        self.assertEqual((self.dir / "etc/apt-mirrors.txt").read_text(), "http://archive.ubuntu.com/ubuntu/\n")

    def test_gives_up_without_installing(self):
        r = self.install(SLOW="9")
        self.assertEqual(r.returncode, 1)
        self.assertIn("::error::", r.stdout)
        self.assertEqual(self.calls("--download-only"), 3)
        self.assertEqual(self.calls("install"), 3)

    def test_cache_goes_in_and_out(self):
        cache = self.dir / "cache"
        cache.mkdir()
        (cache / "old_1.deb").touch()
        r = self.install(APT_CACHE_DIR=str(cache))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.calls("autoclean"), 1)
        self.assertEqual(sorted(p.name for p in cache.iterdir()), ["new_1.deb", "old_1.deb"])


class RetryRelease(Scripts):
    def setUp(self):
        super().setUp()
        # Attempt n of the run ends as RESULTS' nth word.
        self.tool("gh", '''n=$(( $(grep -c rerun "$DIR/log") + 1 ))
result=$(echo $RESULTS | cut -d' ' -f$n)
job() { echo "{\\"name\\": \\"$1\\", \\"conclusion\\": \\"$2\\", \\"steps\\": $3}"; }
case "$*" in
  *rerun*) echo "$*" >> "$DIR/log"; exit;;
  */jobs*)
    linux=$(job "Build Linux .deb (v1.0.0)" success '[{}]')
    case $result in
      no-runner|stopped) mac=$(job "Build macOS arm64 .dmg (v1.0.0)" cancelled '[]');;
      mac-failed) mac=$(job "Build macOS arm64 .dmg (v1.0.0)" failure '[{}]');;
      both) mac=$(job "Build macOS arm64 .dmg (v1.0.0)" cancelled '[]')
            linux=$(job "Build Linux .deb (v1.0.0)" failure '[{}]');;
    esac
    doc="{\\"jobs\\": [$linux, $mac, $(job Publish skipped '[]')]}";;
  *) case $result in ok) c=success;; stopped) c=cancelled;; *) c=failure;; esac
     doc="{\\"status\\": \\"completed\\", \\"conclusion\\": \\"$c\\"}";;
esac
echo "$doc" | jq -r "${@: -1}"
''')

    def retry(self, results, **env):
        r = self.run_script("retry-release-macos.sh", "42", RESULTS=results, GH_REPO="o/r", RETRY_PAUSE="0",
                            RETRY_POLL="0", **env)
        return r, len(self.log.read_text().splitlines())

    def test_until_a_runner_takes_it(self):
        r, reruns = self.retry("no-runner no-runner ok")
        self.assertEqual((r.returncode, reruns), (0, 2), r.stdout + r.stderr)
        self.assertEqual(self.log.read_text().splitlines()[0], "run rerun 42 --failed --repo o/r")

    def test_real_failures_are_left_alone(self):
        for results, expected in [("mac-failed", 0), ("both", 0), ("ok", 0), ("stopped", 0), ("no-runner mac-failed", 1)]:
            with self.subTest(results):
                self.log.write_text("")
                r, reruns = self.retry(results)
                self.assertEqual((r.returncode, reruns), (0, expected), r.stdout + r.stderr)

    def test_stops_after_the_last_try(self):
        r, reruns = self.retry("no-runner no-runner no-runner no-runner", RETRY_TRIES="2")
        self.assertEqual((r.returncode, reruns), (1, 2), r.stdout + r.stderr)
        self.assertIn("::error::", r.stdout)


if __name__ == "__main__":
    unittest.main()
