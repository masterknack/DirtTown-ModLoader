---
name: development-cycle
description: "Implement features and fixes, coordinate local DEV versions, local commits, tests, documentation and progress."
---

# Development cycle
1. Read AGENTS.md and applicable handoff; inspect git status/index, version constants, target task and latest stable tag. Preserve user changes. At new DEV/stable cycle checkpoint coherent intended preceding work locally first (or record HEAD); no unrelated staging. Mark real active work on both Trello boards.
2. For each new version build, run steam-build-monitor before implementation/build planning; notify owner of new public/staging and invoke game-compatibility if relevant. Use knowledge-management before expensive RE. Select narrow tasks and checks; avoid redundant delegation.
3. Implement and update affected docs, SDK, tests, compatibility and aggregate Unreleased. Use next unused local DEV suffix only for a requested/appropriate new version; never infer version from archived notes. Synchronize config.py/state.hpp and relevant docs. Review intended diff and commit new-version source locally before production build. If no changes, record existing matching commit, never create empty commits.
4. Run selected automated checks and standard production build using verified script semantics; no test flags in deployed artifacts. Record commit/config/build IDs/hashes. Fix failures in a new local commit and repeat affected checks. No publish.
5. Install via local-deployment and prepare SDK-based temporary mods and Polish manual test checklist via manual-test-preparation where applicable. Never launch/control game or suggest Computer Use. Code-only/docs-only tasks need not build/deploy unless requested or necessary for behavior validation.
6. Update documentation and both Trello boards based on evidence; Testing while manual checks pending; Done only when applicable checks pass and sync is complete, or explicit local done / sync pending. Record handoff. Report version, commit, docs, build/tests, deployment target/hash, temporary mods, manual steps, Steam changes, both boards, blockers and next action.

Follow [the local build contract](../../workflow/BUILD-CONTRACT.md) for executable build and deployment commands.
