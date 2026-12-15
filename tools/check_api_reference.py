#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
"""Builds the Doxygen API reference and checks the HTML a reader would open.

The pages must name the public surface (core future and context, the log
facade, the asio executor, Signal, Application), must still say the sentences
the public-reference ticket requires a reader to see, and must not name the
testing library or headers under detail, and must not contain the string
.scratch. Whether GitHub Pages has deployed that HTML is outside this check.

Usage: python3 tools/check_api_reference.py
"""

import re
import shutil
import subprocess
import sys
from html import unescape
from pathlib import Path
from typing import Dict, List, Sequence

# Literals a reader can find on the reference. Not derived from the sources.
REQUIRED: Sequence[str] = (
    "as::Future",
    "as::Context",
    "as::log",
    "as::AsioExecutor",
    "as::Signal",
    "as::Application",
)

# Sentences the public-reference ticket requires a reader to see. The wording is
# that ticket's, so the check can fail when a header drops the fact.
SENTENCES: Sequence[str] = (
    "a promise is fulfilled",
    "a future becomes ready",
    "a broken future never runs its continuation",
    "map runs on the fulfilling thread",
    "there is no blocking get or wait",
    "a contract violation aborts in every build",
    "operating-system mechanism",
    "many-shot notifier",
    "optional main() facade",
)

# The testing library and detail headers stay off the site. The string
# `.scratch` must not appear.
FORBIDDEN: Sequence[str] = (
    "as::testing",
    "TestPromise",
    "ReturnFuture",
    "MoveTracer",
    "CopyTracer",
    "as/testing/",
    "as/detail/",
    "as/app/detail/",
    ".scratch",
)

_SETTING = re.compile(r"^([A-Za-z0-9_]+)\s*=\s*(.*)$")
_TAG = re.compile(r"(?is)<script\b[^>]*>.*?</script>|<style\b[^>]*>.*?</style>|<[^>]+>")


def visible_text(html: str) -> str:
    """Returns reader-visible text, with tags and invisible breaks removed."""
    text = unescape(_TAG.sub(" ", html))
    return text.replace("\u200b", "").replace("\u00ad", "")


def names_present(text: str, name: str) -> bool:
    """Returns whether `name` appears as its own identifier, not a longer one."""
    pattern = rf"(?<![\w]){re.escape(name)}(?![\w])"
    return re.search(pattern, text) is not None


def surface_errors(text: str) -> List[str]:
    """Returns errors for a missing name, a missing sentence, or a private surface."""
    errors = [
        f"HTML does not name {name}"
        for name in REQUIRED
        if not names_present(text, name)
    ]
    errors.extend(f"HTML names {name}" for name in FORBIDDEN if name in text)
    errors.extend(
        f"HTML does not say {sentence!r}"
        for sentence in SENTENCES
        if sentence not in text
    )
    return errors


def doxy_settings(doxyfile: str) -> Dict[str, str]:
    """Returns Doxyfile assignments, joining backslash continuations."""
    settings: Dict[str, str] = {}
    pending = ""
    for raw in doxyfile.splitlines():
        line = raw.strip()
        if not pending and (not line or line.startswith("#")):
            continue
        if pending:
            line = pending + " " + line
        if line.endswith("\\"):
            pending = line[:-1].rstrip()
            continue
        pending = ""
        code = line.split("#", 1)[0].strip()
        match = _SETTING.match(code)
        if match:
            settings[match.group(1)] = match.group(2).strip().strip('"').strip("'")
    return settings


def html_directory(root: Path, settings: Dict[str, str]) -> Path:
    """Returns the HTML directory Doxygen will write, and refuses to escape `root`."""
    output = settings.get("OUTPUT_DIRECTORY") or "."
    html_output = settings.get("HTML_OUTPUT") or "html"
    directory = Path(output)
    if not directory.is_absolute():
        directory = root / directory
    directory = (directory / html_output).resolve()
    root_resolved = root.resolve()
    if directory == root_resolved or not directory.is_relative_to(root_resolved):
        raise RuntimeError(f"HTML output {directory} is not inside {root_resolved}")
    return directory


def read_html(directory: Path) -> str:
    """Returns the visible text of every HTML page under `directory`."""
    pages = sorted(path for path in directory.rglob("*.html") if path.is_file())
    if not pages:
        return ""
    chunks = [
        visible_text(path.read_text(encoding="utf-8", errors="replace"))
        for path in pages
    ]
    return "\n".join(chunks)


def check_reference(root: Path) -> List[str]:
    """Runs Doxygen and returns surface errors. Raises if the build cannot start."""
    doxyfile = root / "Doxyfile"
    if not doxyfile.is_file():
        return ["Doxyfile is missing, so there is no API reference HTML"]
    settings = doxy_settings(doxyfile.read_text(encoding="utf-8"))
    html_dir = html_directory(root, settings)
    output_root = html_dir.parent
    if output_root.exists():
        shutil.rmtree(output_root)
    result = subprocess.run(
        ["doxygen", str(doxyfile)],
        cwd=root,
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        detail = (result.stderr or result.stdout or "").strip()
        return [f"doxygen failed ({result.returncode}): {detail}"]
    text = read_html(html_dir)
    if not text:
        return [f"doxygen wrote no HTML under {html_dir}"]
    return surface_errors(text)


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    try:
        errors = check_reference(root)
    except (OSError, RuntimeError) as error:
        print(f"API reference check failed: {error}", file=sys.stderr)
        return 1
    if errors:
        print("API reference check failed:", file=sys.stderr)
        for error in errors:
            print(f"- {error}", file=sys.stderr)
        return 1
    print("API reference names: " + ", ".join(REQUIRED))
    print("API reference says: " + "; ".join(SENTENCES))
    print("API reference rejects: " + ", ".join(FORBIDDEN))
    return 0


if __name__ == "__main__":
    sys.exit(main())
