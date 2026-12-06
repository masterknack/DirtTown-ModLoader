---
name: steam-build-monitor
description: "Check Steam public and staging build IDs and depot manifests before each DEV or stable build; notify on changes."
---

# Steam build monitor
App ID 5275590, branches public and staging. From the repository root run `python .agents/workflow/scripts/steam_build_monitor.py --steamcmd <path-to-steamcmd> --state .codex/state/steam-builds.json`. Confirm the state file is ignored. Anonymous metadata may be incomplete. Use `--input <capture>` with a fresh anonymous `app_info_print 5275590` capture when needed. The monitor rejects captures older than 10 minutes and leaves previous results intact on failure. File age alone cannot establish server freshness.
- Read short summary only. Compare observations against last observed and last verified records (separate). Detect changes in build ID and visible branch depot manifest IDs even if Build ID unchanged; report missing branch as not visible, not confirmed absent; preserve previous observation. Record UTC observed time and source. If query/parser/network failure, no overwrite of last good state, mark unknown and report. Never rely on cached success as current. On first observation report baseline and compare known compatibility record.
- Notify the owner of new staging or public builds and use `game-compatibility` for changed or unverified builds. When staging becomes public, reuse validation only when content hashes and relevant inputs match. Update Trello when the task state changes.
- Check once per version attempt; repeat if inputs change or immediately before authorized publish. If no change and compatibility evidence still valid, proceed without extra agent/RE. A failed check is visible, not 'no update'. Current public verification required for stable publication; staging alone not a blocker for safe public release.

## Isolated staging acquisition

Run `python .agents/workflow/scripts/steam_staging.py --account <authorized-account-name>` from the primary checkout after the owner has signed into its isolated `.codex/cache/steamcmd` client and saved the login there. The workflow refreshes metadata anonymously and requests the exact advertised Windows staging manifest in a separate SteamCMD process using the supplied account name and remembered login. It accepts a download only after SteamCMD confirms that manifest and the expected isolated depot directory contains the game executable and archive. Use the resulting ignored receipt with the existing staging build gate.

The account license determines download access. Report login or entitlement failures and leave the installed branch alone. SteamCMD manages saved authentication. Never inspect, copy or record its authentication data, let prompts collect secrets, or publish console output and cache contents. A later download into the same depot directory can invalidate an earlier receipt. Verify the receipt hashes before reuse. See [the build contract](../../workflow/BUILD-CONTRACT.md).
