#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Print the CHANGELOG section for one version.

Usage: python3 tools/release_notes.py v0.1.0
"""

import argparse
import sys
from pathlib import Path
from typing import Optional, Sequence


def section_for_version(changelog: str, version: str) -> str:
    """Returns the ``## <version>`` section, heading included.

    A leading ``v`` on ``version`` is ignored. The result stops before the
    next heading that starts with ``## ``.

    Raises:
        LookupError: The changelog has no section for ``version``.
    """
    version_number = version[1:] if version.startswith("v") else version
    heading = f"## {version_number}"
    lines = changelog.splitlines()
    start: Optional[int] = None
    for index, line in enumerate(lines):
        if line == heading:
            start = index
            break
    if start is None:
        raise LookupError(version_number)
    end = len(lines)
    for index in range(start + 1, len(lines)):
        if lines[index].startswith("## "):
            end = index
            break
    return "\n".join(lines[start:end]).strip() + "\n"


def main(argv: Optional[Sequence[str]] = None) -> int:
    """Prints one changelog section, or exits non-zero when it is missing."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("version", help="Version, such as v0.1.0 or 0.1.0")
    parser.add_argument(
        "--changelog",
        type=Path,
        default=Path("CHANGELOG.md"),
        help="Path to CHANGELOG.md",
    )
    args = parser.parse_args(list(argv) if argv is not None else None)
    changelog = args.changelog.read_text(encoding="utf-8")
    try:
        notes = section_for_version(changelog, args.version)
    except LookupError:
        print(f"no changelog section for {args.version}", file=sys.stderr)
        return 1
    sys.stdout.write(notes)
    return 0


if __name__ == "__main__":
    sys.exit(main())
