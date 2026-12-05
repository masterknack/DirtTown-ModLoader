---
name: local-deployment
description: "Install each successful version production build into the correct local game directory with rollback and hash verification."
---

# Local deployment
Automatically install successful requested DEV/stable build without separate confirmation where authorized local paths are configured. Discover exact repo/game paths and public/staging identity once; verify actual executable/depot hash and target; never assume parent folder or copy staging onto main install. If ambiguous, report blocker, don't write. Read actual builder/install script; use `-InstallToGame` only if verified production profile and safe target semantics; otherwise use existing supported install mechanism or implement a small safe deterministic helper after inspecting real layout.
Verify production config (same optimized flags, initialization, functionality, security as stable; no test-only flags/env/overrides/mocks/privileged interfaces). Unit test artifacts isolated. Ensure successful required predeploy checks, commit/build provenance, hashes and exact intended files. Confirm game not running; never kill or launch game. Stage and verify files, back up only replaced managed ModLoader files to ignored local location, preserve settings/mods/saves, ensure rollback on partial failure and verify installed SHA-256. Do not overwrite unexpected user files. Never distribute private backups. Keep test mod install separate via manual-test-preparation.
Record source commit, build config, version, game branch/build/hash, target, artifact/installed hashes, rollback location and status. If install fails, restore previous managed files safely, disclose. Report in Polish. No fake success, no Computer Use suggestion. Any changed runtime artifact invalidates affected manual validation.

Follow [the local build contract](../../workflow/BUILD-CONTRACT.md) for executable build and deployment commands.
