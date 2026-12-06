# Minimal local state contract

Prefer existing equivalent records; these suggested files are local and ignored, never required duplicated public documentation. Verify ignore rules first. Do not store credentials, full Steam output, raw private logs, save files or game binaries in state. Only the primary writes shared state; workers return compact evidence. Write atomically where practical.

| File under `.codex/state/` | Contents |
| --- | --- |
| `HANDOFF.md` | One-page actual task/commit, status, next step and evidence pointers |
| `integration.json` | Verified build commands, configured target paths, board/list IDs, tool access and blockers |
| `steam-builds.json` | Monitor-owned observations only; never edit to claim compatibility |
| `compatibility.json` | Per game build/hash and capability, branch, status, evidence/commit, last supported loader when retired |
| `test-results.json` | Check ID, inputs, artifact/hash, command/result, evidence, validation timestamp |
| `deployment.json` | Version, source commit, game target, managed file inventory/hashes, backup/rollback |
| `temporary-mods.json` | Exact created files, hashes, game root, task, retention/cleanup status |
| `release-state.json` | Target version, commit, configuration, local dist hashes, readiness, GitHub/Nexus per-destination actual state |
| `trello-pending.json` | Deduplicated pending board/card updates with reason, no secrets |

No new files are needed until their corresponding procedure runs. State can be stale; verify inputs before reuse. A failed or not-run check is never PASS. A successful Steam metadata observation is not a verified game build. Release authorization is task-scoped, not persistent in state. No background execution. Preserve local artifacts and user edits.
