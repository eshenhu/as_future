#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Checks docs/spec.md rule IDs and the references to them from tests.

A rule is defined by a list item that starts with its bold ID, for example
``- **AS-FP-001** A promise is fulfilled exactly once.``. Tests reference a rule by
writing its ID anywhere in a source file (usually in a comment above the test).

Usage: python3 tools/check_spec.py [--spec docs/spec.md] [--tests test testing]
"""

import argparse
import re
import sys
from collections import Counter
from pathlib import Path
from typing import List, Optional, Sequence, Tuple

RULE_ID = r"AS-[A-Z]{2}-\d{3}"
_DEFINITION = re.compile(r"^\s*[-*]\s+\*\*(AS-[A-Za-z]+-\d+)\*\*", re.MULTILINE)
_REFERENCE = re.compile(r"\b(AS-[A-Z]{2}-\d{3})\b")
_CANONICAL = re.compile(rf"^{RULE_ID}$")

DEFAULT_SUFFIXES: Tuple[str, ...] = (".cpp", ".h", ".cc", ".py")


def parse_rule_ids(spec_text: str) -> List[str]:
    """Returns the rule IDs defined in the spec, in document order."""
    return _DEFINITION.findall(spec_text)


def validate_spec(spec_text: str) -> List[str]:
    """Returns human-readable errors for malformed, duplicate or missing rules."""
    ids = parse_rule_ids(spec_text)
    if not ids:
        return ["spec defines no rules"]
    errors = [
        f"malformed rule ID {rule_id} (expected AS-XX-NNN)"
        for rule_id in ids
        if not _CANONICAL.match(rule_id)
    ]
    counts = Counter(ids)
    errors.extend(
        f"duplicate rule ID {rule_id} ({count} definitions)"
        for rule_id, count in counts.items()
        if count > 1
    )
    return errors


def find_unknown_references(
    known_ids: Sequence[str],
    directories: Sequence[Path],
    suffixes: Tuple[str, ...] = DEFAULT_SUFFIXES,
) -> List[str]:
    """Returns an error for every rule ID used in a source file but not in the spec.

    Directories that do not exist are skipped, so the check works before the test
    trees are created.
    """
    known = set(known_ids)
    errors: List[str] = []
    for directory in directories:
        if not directory.is_dir():
            continue
        for path in sorted(directory.rglob("*")):
            if path.suffix not in suffixes or not path.is_file():
                continue
            for rule_id in sorted(set(_REFERENCE.findall(path.read_text()))):
                if rule_id not in known:
                    errors.append(f"{path}: references unknown rule {rule_id}")
    return errors


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--spec", type=Path, default=Path("docs/spec.md"))
    parser.add_argument(
        "--tests", type=Path, nargs="*", default=[Path("test"), Path("testing")]
    )
    args = parser.parse_args(argv)

    spec_text = args.spec.read_text()
    errors = validate_spec(spec_text)
    errors.extend(find_unknown_references(parse_rule_ids(spec_text), args.tests))
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if not errors:
        print(f"ok: {len(parse_rule_ids(spec_text))} rules")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
