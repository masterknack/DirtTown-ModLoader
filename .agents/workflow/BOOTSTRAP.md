# One-time project integration and verification

Read `BUILD-CONTRACT.md` for the supplied actual builder and wrapper. Validate current repo matches the audited scripts. Use the wrapper as the local version build entry point; CI invokes the same builder in its checked-out source. The raw `-InstallToGame` is blocked.

Use once after installing this package, again only when relevant integrations change. Do not load all 18 skills in every session. This package supplies policies and a tested metadata parser; it does not pretend to know the current Windows filesystem, installed Codex model catalog, build flags or live workflows. Do not start a build, deploy, edit boards or publish during the initial read-only audit.

## Read-only audit

1. Confirm repo root, trusted project configuration, effective AGENTS.md (including any nested overrides), named agents and discovered skills. Read `.codex/config.toml` and check for local/user conflicts. Compare effective runtime settings where exposed; reading TOML is not proof of effective loading. If useful, spawn a small read-only economy task and verify actual reported model/effort; do not claim unverifiable telemetry. Model availability and effort depend on client/account. Preserve existing MCP/permissions. No unapproved model fallback.
2. Inspect `scripts/build.ps1`, `build_exe.bat`, existing install paths, `scripts/verify_release.py`, actual Python/native test commands and CI workflow files. Determine exact production build profile/flags and output inventory. Existing docs mention `-Profile dev -InstallToGame`; do not run it before proving production equivalence and target safety. Find any debug/test-only compiler defines, environment overrides, test API and different initialization paths. Check standard launcher config and security defaults. Determine whether CI can publish exact locally validated artifacts or reliably reproduce equivalent artifacts. Record mismatches rather than assume.
3. Discover Windows Steam install and authorized public/staging paths, SteamCMD or existing authenticated metadata/download method. Verify staging can be obtained using owner's existing access; no credentials on command line or stored in repo. Do not switch active Steam branch or overwrite installed game. Test read-only app metadata with helper script after local ignored state is ready. Initial observation is baseline, not evidence of compatibility. Identify local executable/depot hash and branch only from real evidence.
4. Discover existing private/public Trello boards and list/card mappings with read-only authorized calls, and check Nexus/GitHub workflow names, input names and access without exposing secrets or mutating remote resources. Do not create boards/lists. Check IDA MCP and actual RE notes paths if relevant.
5. Identify conflicts with `RELEASING.md`, current docs, actual builder, nested agent rules and package exclusions. Record concise readiness matrix: PASS, BLOCKED or NOT VERIFIED; exact path/symbol or permission blocker. No fake success.

## Local integration after owner requests implementation

- Preserve existing config and user edits. Add `/.codex/state/`, `/.codex/cache/` and `__pycache__/` exclusions to local `.git/info/exclude` or merge into existing ignore rules as appropriate; verify using `git check-ignore`. If files already tracked, stop and resolve rather than assume ignored. Keep test captures, game backups, temporary mods, private RE notes outside public Git/dist. Do not overwrite `.gitignore`.
- Reconcile `RELEASING.md` and contradictory existing agent instructions with the local-commit-first and production-equivalent policies. Update only relevant docs. Use one canonical source per contract. No automatic changes to remote settings.
- Integrate the monitor into the version build entry point, before each DEV/stable build, with existing scripts and a short JSON summary. Do not introduce recursive builds or invoke AI from the script. The agent handles compatibility and notices from output; a script alone does not auto-fix compatibility. Ensure no-change path is fast, errors explicit, public not falsely marked current. If integrating into all builds, avoid running on isolated unit-test invocations; document actual entry point. Do not create background jobs.
- Implement or adapt local deployment using verified production artifacts and real local target paths: hash inventory, safe staging/backup/rollback, game-not-running guard, no user data overwrite, test mod ownership. Reuse existing mechanisms first. No manual flags, no forced game shutdown/launch. If target or profile uncertain, block deployment and report.
- Add local checks to existing tests where useful; test Steam helper (`python -m unittest discover -s .agents/workflow/tests -v`), verify actual project build separately. Verify no private files in Git or packages. Commit only scoped integration changes locally once coherent; no push, tags, release or Nexus writes. Trello writes only when real development task status changes.
- Save compact local integration record (not secrets): validated commands, production profile, path references, Steam access, board IDs/list mapping, CI artifact strategy, unresolved blockers. Do not copy entire environment or docs. Update actual project docs where appropriate. Re-read only when needed.

## Initial report (Polish)

- Effective config and agent/skill discovery; separate runtime facts from file contents.
- Production builder/flags and deployment paths; test-only contamination checks.
- Steam metadata source and public/staging visibility; download method verified or pending.
- Git/CI release artifact strategy, Trello private/public and Nexus access independently.
- Conflicts and exact implementation steps; no false PASS. Proceed with authorized local integration without publishing.
