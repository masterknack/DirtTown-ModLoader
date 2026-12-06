---
name: session-handoff
description: "Resume or transfer a development session using concise local state instead of reading all prior context."
---

# Handoff
At start of substantial resumed work read ignored `.codex/state/HANDOFF.md` if present, git status and HEAD, current version, then relevant source. Treat stale handoff as hints, not authority. Update at milestones and before stopping: objective, actual version/branch/commit, intended changed paths, outstanding manual tests, deployed build/game/hash, temporary mod ownership record, Steam public/staging observations, test results, documentation/Trello pending, next action, pointers to evidence. Keep concise (roughly one page), no full chat, no secrets, no private paths in public docs. Use existing equivalent records if available. Never invent completed steps. Do not commit cache or local handoff.
