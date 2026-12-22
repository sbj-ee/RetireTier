#!/usr/bin/env python3
"""Print a version's section of CHANGELOG.md, for its GitHub release.

    tools/release_notes.py X.Y.Z [CHANGELOG.md]

The "## [X.Y.Z] - date" heading is left out, and links to files in the
repository are made absolute, at the version's tag. Fails if the version has
no section, no date, or nothing in its section.
"""
import pathlib
import re
import sys

REPO = "https://github.com/sbj-ee/RetireTier"
HEADING = re.compile(r"^## \[([^\]]+)\](.*)$")
DATE = re.compile(r"^ - \d{4}-\d{2}-\d{2}\s*$")
# "](path" where path is not a URL, an anchor or a mail address.
RELATIVE_LINK = re.compile(r"\]\((?!https?://|#|mailto:)(?:\./)?")


def release_notes(changelog: str, version: str) -> str:
    lines = changelog.splitlines()
    headings = [(i, m) for i, line in enumerate(lines) if (m := HEADING.match(line))]
    found = [n for n, (_, m) in enumerate(headings) if m.group(1) == version]
    if len(found) != 1:
        raise ValueError(f"expected one '## [{version}] - YYYY-MM-DD' heading, found {len(found)}")
    n = found[0]
    start, heading = headings[n]
    if not DATE.match(heading.group(2)):
        raise ValueError(f"the [{version}] heading has no release date: {heading.group(0)}")
    end = headings[n + 1][0] if n + 1 < len(headings) else len(lines)
    notes = "\n".join(lines[start + 1 : end]).strip()
    if not notes:
        raise ValueError(f"the [{version}] section is empty")
    return RELATIVE_LINK.sub(f"]({REPO}/blob/v{version}/", notes) + "\n"


def main() -> int:
    if len(sys.argv) not in (2, 3):
        print(__doc__, file=sys.stderr)
        return 2
    default = pathlib.Path(__file__).resolve().parent.parent / "CHANGELOG.md"
    path = pathlib.Path(sys.argv[2]) if len(sys.argv) == 3 else default
    try:
        notes = release_notes(path.read_text(encoding="utf-8"), sys.argv[1])
    except ValueError as e:
        print(f"{path}: {e}", file=sys.stderr)
        return 1
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stdout.write(notes)
    return 0


if __name__ == "__main__":
    sys.exit(main())
