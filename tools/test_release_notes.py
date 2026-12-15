# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Tests for tools/release_notes.py. Run: python3 -m unittest discover -s tools"""

import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import release_notes

REPO_CHANGELOG = Path(__file__).resolve().parent.parent / "CHANGELOG.md"

INLINE_CHANGELOG = """\
# Changelog

## 0.1.0

First release.

### Futures

A promise is fulfilled once.

## 0.2.0

SECOND_ONLY later section.
"""

SECTION_0_1_0 = """\
## 0.1.0

First release.

### Futures

A promise is fulfilled once.
"""


class ExtractReleaseNotesTest(unittest.TestCase):
    def test_Given_InlineChangelog_When_VersionIsAsked_Then_ReturnsThatSectionOnly(
        self,
    ) -> None:
        for version in ("v0.1.0", "0.1.0"):
            with self.subTest(version=version):
                notes = release_notes.section_for_version(INLINE_CHANGELOG, version)
                self.assertEqual(notes, SECTION_0_1_0)

    def test_Given_MissingVersion_When_Run_Then_ExitsNonZeroAndPrintsNoNotes(
        self,
    ) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "CHANGELOG.md"
            path.write_text(INLINE_CHANGELOG, encoding="utf-8")
            stdout = io.StringIO()
            stderr = io.StringIO()
            with (
                contextlib.redirect_stdout(stdout),
                contextlib.redirect_stderr(stderr),
            ):
                code = release_notes.main(["9.9.9", "--changelog", str(path)])
        printed = stdout.getvalue() + stderr.getvalue()
        self.assertNotEqual(code, 0)
        self.assertNotIn("## ", printed)
        self.assertNotIn("First release", printed)
        self.assertNotIn("SECOND_ONLY", printed)

    def test_Given_RepoChangelog_When_VersionIsV010_Then_PrintsThatSection(
        self,
    ) -> None:
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            code = release_notes.main(
                ["v0.1.0", "--changelog", str(REPO_CHANGELOG)]
            )
        notes = stdout.getvalue()
        headings = [line for line in notes.splitlines() if line.startswith("## ")]
        self.assertEqual(code, 0)
        self.assertEqual(headings, ["## 0.1.0"])
        self.assertIn("First release of as_future", notes)
        self.assertIn("### Application", notes)
        self.assertNotIn("# Changelog", notes)


WORKFLOW = (
    Path(__file__).resolve().parent.parent / ".github" / "workflows" / "release.yml"
)


def _run_scripts(workflow: str) -> list[str]:
    """Return the shell text of each ``run:`` step.

    Values under ``env:`` stay out of the result, so a GitHub expression
    there is not treated as shell. The checkout ``ref:`` input is not a
    ``run:`` script either.
    """
    scripts: list[str] = []
    lines = workflow.splitlines()
    index = 0
    while index < len(lines):
        line = lines[index]
        stripped = line.lstrip(" ")
        indent = len(line) - len(stripped)
        if not stripped.startswith("run:"):
            index += 1
            continue
        rest = stripped[len("run:") :].strip()
        if rest == "" or rest[0] in {"|", ">"}:
            block: list[str] = []
            index += 1
            while index < len(lines):
                nxt = lines[index]
                if nxt.strip() == "":
                    block.append("")
                    index += 1
                    continue
                next_indent = len(nxt) - len(nxt.lstrip(" "))
                if next_indent <= indent:
                    break
                block.append(nxt.strip())
                index += 1
            scripts.append("\n".join(block).strip())
            continue
        scripts.append(rest)
        index += 1
    return scripts


class ReleaseWorkflowTest(unittest.TestCase):
    def test_Given_ReleaseWorkflow_When_Read_Then_PublishesTagFromChangelog(
        self,
    ) -> None:
        text = WORKFLOW.read_text(encoding="utf-8")
        self.assertIn("push:", text)
        self.assertIn('"v*"', text)
        self.assertIn("tools/release_notes.py", text)
        self.assertIn("gh release create", text)
        self.assertIn("GH_TOKEN", text)
        self.assertIn("contents: write", text)
        self.assertNotIn("Phase 8", text)
        self.assertIn("ref: ${{ github.ref_name }}", text)

        scripts = _run_scripts(text)
        self.assertEqual(len(scripts), 2)
        shell = "\n".join(scripts)
        self.assertIn('tools/release_notes.py "$TAG"', shell)
        self.assertIn('gh release create "$TAG"', shell)
        self.assertIn('--title "$TAG"', shell)
        for script in scripts:
            self.assertNotIn("${{", script)
            self.assertIn("$TAG", script)
        self.assertEqual(text.count("TAG: ${{ github.ref_name }}"), 2)
