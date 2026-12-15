# Issue tracker: GitHub

Issues for this repo are GitHub issues. There is no local markdown tracker.

## When a skill says "publish to the issue tracker"

Open a GitHub issue with `gh issue create`. Do not create a `.scratch/` directory.

## When a skill says "fetch the relevant ticket"

Read the issue with `gh issue view <number>`. The user will normally pass the issue number.

## Triage

Use the labels in `triage-labels.md`.

## Wayfinding

There is no local map file. A skill that asks for `.scratch/<effort>/map.md`, a child ticket file, or a frontier scan uses the GitHub issue instead, and does not create those paths.
