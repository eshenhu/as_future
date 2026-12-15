# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Tests for the user-facing CHANGELOG. Run: python3 -m unittest discover -s tools"""

import re
import unittest
from pathlib import Path

CHANGELOG = Path(__file__).resolve().parent.parent / "CHANGELOG.md"


class ChangelogTest(unittest.TestCase):
    def setUp(self) -> None:
        self.assertTrue(
            CHANGELOG.is_file(),
            "CHANGELOG.md is missing from the repository root",
        )
        self.text = CHANGELOG.read_text(encoding="utf-8")

    def test_Given_Changelog_When_Read_Then_HasReleaseSection(self) -> None:
        self.assertRegex(self.text, r"(?m)^## 0\.1\.0\s*$")

    def test_Given_Changelog_When_Read_Then_CoversFuturesAndContext(self) -> None:
        for name in ("Future", "Promise", "Context"):
            self.assertIn(name, self.text)
        has_then_or_continuation = "then" in self.text or "continuation" in self.text
        self.assertTrue(has_then_or_continuation)

    def test_Given_Changelog_When_Read_Then_CoversExecutorsAndTimers(self) -> None:
        for name in ("Executor", "Timer", "Thread"):
            self.assertIn(name, self.text)

    def test_Given_Changelog_When_Read_Then_CoversComposition(self) -> None:
        covered = any(name in self.text for name in ("whenAll", "whenAny", "whenOk"))
        self.assertTrue(covered)

    def test_Given_Changelog_When_Read_Then_SignalIsAManyShotNotifier(self) -> None:
        self.assertIn("Signal", self.text)
        self.assertIn("many-shot", self.text)
        self.assertIn("notifier", self.text)
        for sentence in re.split(r"[.\n]", self.text):
            mentions_signal = re.search(r"\bSignal\b", sentence) is not None
            calls_it_posix = mentions_signal and "POSIX" in sentence
            if calls_it_posix:
                self.assertRegex(sentence, r"\bnot\b")

    def test_Given_Changelog_When_Read_Then_CoversTheApplicationFacade(self) -> None:
        self.assertIn("Application", self.text)

    def test_Given_Changelog_When_Read_Then_IsNotAPlanReplay(self) -> None:
        for banned in ("Q63", "v15", "revision history"):
            self.assertNotIn(banned, self.text)
