---
name: steam-build-monitor
description: "Check Steam public and staging build IDs and depot manifests before each DEV or stable build; notify on changes."
---

# Steam build monitor
App ID 5275590, branches public and staging. From the repository root run `python .agents/workflow/scripts/steam_build_monitor.py --steamcmd <path-to-steamcmd> --state .codex/state/steam-builds.json`. Confirm the state file is ignored. Anonymous metadata may be incomplete. Use `--input <capture>` with a fresh `app_info_print 5275590` capture from an authorized Steam session when needed. The monitor rejects captures older than 10 minutes and leaves previous results intact on failure. File age alone cannot establish server freshness.
- Read short summary only. Compare observations against last observed and last verified records (separate). Detect changes in build ID and visible branch depot manifest IDs even if Build ID unchanged; report missing branch as not visible, not confirmed absent; preserve previous observation. Record UTC observed time and source. If query/parser/network failure, no overwrite of last good state, mark unknown and report. Never rely on cached success as current. On first observation report baseline and compare known compatibility record.
- Notify the owner of new staging or public builds and use `game-compatibility` for changed or unverified builds. When staging becomes public, reuse validation only when content hashes and relevant inputs match. Update Trello when the task state changes.
- Check once per version attempt; repeat if inputs change or immediately before authorized publish. If no change and compatibility evidence still valid, proceed without extra agent/RE. A failed check is visible, not 'no update'. Current public verification required for stable publication; staging alone not a blocker for safe public release.

## Isolated staging acquisition

The monitor's `staging_download` list supplies the manifest-pinned Steam console command for each visible Windows depot that differs from public. Execute the command in an existing authorized Steam console or in an isolated SteamCMD installation with an authorized interactive session. SteamCMD's default download path is relative to that isolated installation. Steam desktop reports the content directory when the command completes. Verify the reported path is separate from any Steam-managed `steamapps/common` installation before recording the downloaded copy. Keep a receipt and hashes tied to the exact depot and manifest. Reuse an already verified copy of that manifest when available.

Visible metadata establishes the manifest ID. An account license determines download access. If Steam reports `No subscription`, record the failure and leave the installed branch and files alone. Keep credentials, session tokens and Steam Guard codes out of commands handed to automation and out of the repository. See `.agents/workflow/BUILD-CONTRACT.md` for the build gate.
