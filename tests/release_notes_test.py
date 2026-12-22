"""tools/release_notes.py: a version's changelog section as release notes."""
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
from release_notes import release_notes  # noqa: E402

SAMPLE = """# Changelog

## [Unreleased]

### Added

- Not out yet.

## [1.1.0] - 2026-01-02

### Added

- See [the docs](docs/a.md#part), [web](https://example.com) and [here](#x).

## [1.0.1] - 2026-01-01

## [1.0.0]

- First.
"""


class ReleaseNotes(unittest.TestCase):
    def test_section(self):
        self.assertEqual(
            release_notes(SAMPLE, "1.1.0"),
            "### Added\n\n- See [the docs](https://github.com/sbj-ee/RetireTier/blob/v1.1.0/docs/a.md#part), "
            "[web](https://example.com) and [here](#x).\n",
        )

    def test_refuses(self):
        for version, why in [("2.0.0", "found 0"), ("1.1", "found 0"), ("Unreleased", "no release date"),
                             ("1.0.0", "no release date"), ("1.0.1", "is empty")]:
            with self.subTest(version), self.assertRaisesRegex(ValueError, why):
                release_notes(SAMPLE, version)
        with self.assertRaisesRegex(ValueError, "found 2"):
            release_notes(SAMPLE + "\n## [1.1.0] - 2026-01-03\n\n- Again.\n", "1.1.0")

    def test_every_release_in_the_changelog(self):
        changelog = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
        versions = re.findall(r"^## \[(\d[^\]]*)\]", changelog, re.M)
        self.assertTrue(versions)
        for version in versions:
            with self.subTest(version):
                # GitHub allows 125,000 characters; leave room for the generated list.
                self.assertLess(len(release_notes(changelog, version)), 100_000)

    def test_the_current_version_has_notes(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        version = re.search(r"^\s*VERSION\s+([0-9.]+)", cmake, re.M).group(1)
        release_notes((ROOT / "CHANGELOG.md").read_text(encoding="utf-8"), version)


if __name__ == "__main__":
    unittest.main()
