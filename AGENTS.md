# AGENTS.md

Read [instruction.md](instruction.md) before changing anything. It is the single source of truth for scope, style, concurrency rules, testing and Bazel conventions.

Quick pointers:

- Design: [docs/plan.md](docs/plan.md)
- Vocabulary (use these terms, avoid the `_Avoid_` ones): [GLOSSARY.md](GLOSSARY.md)
- Recorded decisions: [docs/adr/](docs/adr/)
- Verify with `bazel test //... --config=ci` (and the sanitizer configs) before claiming work is done.

## Agent skills

### Issue tracker

GitHub issues. See `docs/agents/issue-tracker.md`. Do not add a `.scratch/` directory.

### Triage labels

Default five-role vocabulary: `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` and `docs/adr/` at the repo root. See `docs/agents/domain.md`.
