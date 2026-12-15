# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Tests for tools/check_spec.py. Run: python3 -m unittest discover -s tools"""

import tempfile
import unittest
from pathlib import Path

import check_spec

SPEC = """\
## Futures

- **AS-FP-001** A promise is fulfilled exactly once.
- **AS-FP-002** A future has at most one continuation.

Plain mention of AS-FP-001 in prose is not a definition.
"""


class ParseRuleIdsTest(unittest.TestCase):
    def test_Given_Spec_When_Parsing_Then_ReturnsDefinedIdsInOrder(self) -> None:
        self.assertEqual(check_spec.parse_rule_ids(SPEC), ["AS-FP-001", "AS-FP-002"])

    def test_Given_NoRules_When_Parsing_Then_ReturnsEmptyList(self) -> None:
        self.assertEqual(check_spec.parse_rule_ids("# Title\n\ntext\n"), [])


class ValidateSpecTest(unittest.TestCase):
    def test_Given_DuplicateId_When_Validating_Then_ReportsIt(self) -> None:
        text = "- **AS-FP-001** a\n- **AS-FP-001** b\n"
        errors = check_spec.validate_spec(text)
        self.assertEqual(len(errors), 1)
        self.assertIn("AS-FP-001", errors[0])
        self.assertIn("duplicate", errors[0])

    def test_Given_MalformedId_When_Validating_Then_ReportsIt(self) -> None:
        errors = check_spec.validate_spec("- **AS-FP-1** too short\n")
        self.assertEqual(len(errors), 1)
        self.assertIn("AS-FP-1", errors[0])

    def test_Given_NoRulesAtAll_When_Validating_Then_ReportsIt(self) -> None:
        errors = check_spec.validate_spec("# empty\n")
        self.assertEqual(len(errors), 1)
        self.assertIn("no rules", errors[0])

    def test_Given_ValidSpec_When_Validating_Then_NoErrors(self) -> None:
        self.assertEqual(check_spec.validate_spec(SPEC), [])


class FindUnknownReferencesTest(unittest.TestCase):
    def test_Given_TestReferencesUnknownId_When_Checking_Then_ReportsFileAndId(
        self,
    ) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            test_file = Path(tmp) / "a_test.cpp"
            test_file.write_text("// AS-FP-001 AS-FP-999\nTEST(A, B) {}\n")
            errors = check_spec.find_unknown_references(
                ["AS-FP-001"], [Path(tmp)], suffixes=(".cpp",)
            )
        self.assertEqual(len(errors), 1)
        self.assertIn("AS-FP-999", errors[0])
        self.assertIn("a_test.cpp", errors[0])

    def test_Given_AllReferencesKnown_When_Checking_Then_NoErrors(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "a_test.cpp").write_text("// AS-FP-001\n")
            self.assertEqual(
                check_spec.find_unknown_references(
                    ["AS-FP-001"], [Path(tmp)], suffixes=(".cpp",)
                ),
                [],
            )

    def test_Given_MissingDirectory_When_Checking_Then_IsIgnored(self) -> None:
        self.assertEqual(
            check_spec.find_unknown_references(
                ["AS-FP-001"], [Path("/nonexistent/dir")], suffixes=(".cpp",)
            ),
            [],
        )


if __name__ == "__main__":
    unittest.main()
