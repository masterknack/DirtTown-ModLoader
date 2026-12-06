---
name: knowledge-management
description: "Reuse existing project maps, technical decisions, RE evidence and compatibility records instead of repeating analysis."
---

# Knowledge first
Search existing docs, symbol index, git diff and handoff before broad scans/IDA. Use root README, sdk/DESIGN.md, native source map and local RE_FUNCTION_CATALOG.md as targeted starting points. Reuse existing records; create small indexes only if missing, pointing to original paths/symbols rather than copying all content. Keep RE notes private, respect gitignore. Store machine-specific state/cache in ignored `.codex/state/` and `.codex/cache/`. No credentials or full game binaries in logs/docs.
Record verified findings with source path/symbol, game build/hash, relevant commit, evidence/confidence, constraints, rejected approaches and next action. Update stale records when evidence changes; never treat old offsets as current. Distinguish planned, inferred, static verified and runtime verified. Read only sections relevant to task. Prefer deterministic tools and compact outputs. Avoid adding new documents when existing one serves same purpose.
