# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Tests for the repository README. Run: python3 -m unittest discover -s tools"""

import unittest
from pathlib import Path

README = Path(__file__).resolve().parents[1] / "README.md"

SAMPLE_NAMES = (
    "promise_from_thread",
    "chained_then",
    "when_all",
    "bind",
    "when_ok",
    "map_and_then",
    "application",
)


class ReadmeOverviewTest(unittest.TestCase):
    def setUp(self) -> None:
        self.assertTrue(README.is_file(), "README.md is missing")
        self.readme = README.read_text(encoding="utf-8")

    def test_Given_Readme_When_Read_Then_StatesNonBlockingAndNoBlockingGetOrWait(
        self,
    ) -> None:
        self.assertIn("non-blocking", self.readme)
        self.assertIn("no blocking `get()` or `wait()`", self.readme)

    def test_Given_Readme_When_Read_Then_StatesExpectedFailuresAreValues(
        self,
    ) -> None:
        self.assertIn(
            "Expected failures are values (`Expected`)",
            self.readme,
        )

    def test_Given_Readme_When_Read_Then_ShowsTheBazelModuleDependency(
        self,
    ) -> None:
        self.assertIn(
            'bazel_dep(name = "as_future", version = "0.1.0")',
            self.readme,
        )

    def test_Given_Readme_When_Read_Then_StatesAContractViolationAbortsInEveryBuild(
        self,
    ) -> None:
        self.assertIn(
            "A contract violation aborts in every build",
            self.readme,
        )
        self.assertIn("not only in a debug build", self.readme)

    def test_Given_Readme_When_Read_Then_LinksApiReferenceLifetimeAdrsAndSamples(
        self,
    ) -> None:
        self.assertIn("https://eshenhu.github.io/as_future/", self.readme)
        self.assertIn("docs/lifetime.md", self.readme)
        self.assertIn("docs/adr/", self.readme)
        self.assertIn("examples/", self.readme)
        self.assertNotIn("--@spdlog//:use_fmt=false", self.readme)
        self.assertNotIn("GitHub Actions", self.readme)

    def test_Given_Readme_When_Read_Then_OmitsScratchAndBehaviourSpecRuleIds(
        self,
    ) -> None:
        self.assertNotIn(".scratch", self.readme)
        self.assertNotIn("AS-", self.readme)

    def test_Given_Readme_When_Read_Then_StatesPromiseFutureAndContinuation(
        self,
    ) -> None:
        self.assertIn(
            "When a promise is fulfilled, the future becomes ready.",
            self.readme,
        )
        self.assertIn("A continuation runs on a context.", self.readme)

    def test_Given_Readme_When_Read_Then_StatesWhatTheLibraryRefuses(
        self,
    ) -> None:
        self.assertIn("Futures do not carry exceptions.", self.readme)
        self.assertIn("no `ThreadPool` in this version", self.readme)
        self.assertIn("no Windows/MSVC", self.readme)

    def test_Given_Readme_When_Read_Then_PointsAtSamplesAndHowToRunThem(
        self,
    ) -> None:
        for name in SAMPLE_NAMES:
            self.assertIn(f"`{name}`", self.readme)
        self.assertIn("`bazel test //...`", self.readme)
        self.assertIn("builds the samples and does not run them", self.readme)
        self.assertIn("`bazel run //examples:<name>`", self.readme)

    def test_Given_Readme_When_Read_Then_LinksTheBehaviourSpecWithoutRestatingIt(
        self,
    ) -> None:
        self.assertIn("docs/spec.md", self.readme)
