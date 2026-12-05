# DirtTown ModLoader â€” Agent Guidelines

Project guidelines and invariants for **DirtTown ModLoader** (Windows x64 resource-replacement & sandboxed Lua 5.4 mod loader for **Dirt Town**).

## Repository Layout

- `src/loader/` â€” Python 3.11+ CLI launcher & session supervisor (packaged via PyInstaller into `modloader_dt.exe`):
  - `cli.py`, `session.py`, `monitor.py` (Steam process supervision, `GameJobObject`, `ConsoleCloseGuard`), `bridge.py` (DLL injection + TSV IPC), `config.py` (config/state/locking/logging), `archive.py` (DIGP `data.pack`), `mods.py` (folder & direct `.zip` mods, profiles), `toml_validator.py` (data-driven preflight validation), `pe_scan.py` (PE64 AOB/IAT pre-check), `report.py`, `onboarding.py`, `telemetry.py` (strictly opt-in Sentry).
- `src/hook/` â€” Native x64 C++20 DLL (`dt_hook.dll`, statically linked with vendored MinHook 1.3.4 & Lua 5.4.7):
  - `main.cpp`, `state.hpp`, `scanner.cpp/.hpp` (fail-closed PE64 `.text` AOB + IAT), `metadata.cpp` (V6 manifest, IPC, unified live log stream), `resource_hook.cpp` (DIGP overlay + `GameByteString`), `parser_hook.cpp` (UCRT `fatal:` capture), `script_host.cpp/.hpp` (Lua 5.4.7 sandbox, TOML patcher, events/timers/bus), `sim_input_hook.cpp` (`Sim::step` tick, 84-action input snapshot, `SDL_GetWindowFlags` cursor mode), `mod_storage.cpp/.hpp` (`dt.storage`), `ui_panel.cpp` (native Dear ImGui **MODS** panel, Welcome modal, Lua panels, HUD/toasts/toolbar).
- `sdk/` â€” Modding SDK docs (`sdk/docs/*.md`), architecture & roadmap (`sdk/DESIGN.md`), LuaLS stubs (`sdk/lua/dt.lua`), templates (`sdk/templates/`), and runnable examples (`sdk/examples/`).
- `tests/` â€” Python unit tests (`tests/python/`) and native C++ hook tests (`tests/cpp/hook_tests.cpp`).
- `scripts/` â€” Unified PowerShell builder (`scripts/build.ps1`), changelog extractor, and release ZIP verifier (`scripts/verify_release.py`).
- Gitignored local dirs: `/docs/` (reverse-engineering notes & function catalog), `experimental/`, `tools/` (`digmesh.py` / Blender tools), `*.i64`.

## Architecture & Safety Invariants

1. **Fail-closed AOB & IAT scanning**:
   - Every engine hook must resolve via exact verified build SHA-256 or a unique (count == 1) `.text` AOB signature + RIP-relative/IAT resolution in **both** `src/hook/scanner.cpp` and `src/loader/pe_scan.py`.
   - Never fall back to guessing RVAs on unknown builds; optional subsystems (UI, tick, input, HUD, vehicle/world APIs) must degrade independently without breaking Dynamic Overlay or crashing the game.
2. **Lua 5.4 sandbox & thread safety**:
   - Keep `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`, and binary bytecode blocked.
   - Maintain VM memory caps (8 MiB), per-call/per-frame/per-tick instruction limits, per-mod error isolation, and 3-error automatic circuit breakers.
   - Serialize all Lua VM calls safely across hooks and guard hot paths (`ImGui::Render`, `Sim::step`) with zero per-frame table allocations and lock-free fast checks.
3. **Zero external runtime DLLs**:
   - `dt_hook.dll` must statically link MinGW runtimes (`-static -static-libgcc -static-libstdc++`) and import only Windows system DLLs (verified by `objdump` in `scripts/build.ps1`).
4. **Version synchronization**:
   - `VERSION` in `src/loader/config.py` and `MODLOADER_VERSION` in `src/hook/state.hpp` **must always match** (checked by `scripts/build.ps1`).
5. **Privacy & telemetry (`src/loader/telemetry.py`)**:
   - Telemetry is strictly opt-in (`crash_reporting = false` by default). Never collect Steam IDs, hostnames, OS usernames, mod names, or player Lua script errors.
6. **SDK & Release hygiene (Progressive Disclosure)**:
   - Keep common Lua APIs concise with sensible defaults (`sdk/DESIGN.md`).
   - Whenever adding a capability or SDK doc/example, update: `dt.has(...)`, `sdk/lua/dt.lua`, `sdk/DESIGN.md`, `sdk/docs/`, `sdk/examples/`, `CHANGELOG.md`, and `REQUIRED_ENTRIES_BY_PROFILE` in `scripts/verify_release.py`.


## Mandatory workflow and authority (v2)

- The primary owns delivery, Git, deployment, external writes and final validation. Load only relevant skills under `.agents/skills/`; their instructions extend this file, not override it. Follow the actual source and scripts; if RELEASING.md or an older instruction conflicts with this policy, reconcile it locally and report the change. Never hardcode the current release, paths or supported builds from historical notes.
- Documentation is a mandatory deliverable for every behavior/API/compatibility change. Keep English project docs, SDK and public release notes accurate; communicate with the owner and write manual test instructions in Polish. Roadmaps are not proof of implementation. No invented outcomes.
- DEV iterations are local only. Stable preparation is local until the owner explicitly authorizes publication of the exact version and destination(s). Updating the two established Trello boards is separately authorized during work, with public-safe content only. Never publish DEV binaries, tags, commits or private research remotely without explicit authorization; the normal policy is no remote DEV releases. No force-push, tag replacement, destructive reset or deletion of user files. Do not silently change architecture, introduce major dependencies, break stable Lua APIs or remove significant features; obtain owner approval. Old game-build support follows the policy below.
- **Local commit first:** for every DEV or stable version cycle, inspect Git status and index first. If coherent, in-scope preceding work needs saving, checkpoint it locally before version preparation; do not capture unrelated/unknown user changes or pre-staged changes. If no eligible changes exist, record HEAD, not an empty commit. After implementation, version synchronization and documentation, commit the intended new-version source BEFORE its production build/packaging/deployment. Use explicit paths, inspect staged diff, never `git add -A`. If unrelated changes would contaminate artifacts, isolate the committed tree (safe worktree or equivalent) or stop; never reset/stash user work automatically. No remote action. Failed builds may have local commits but are not ready. Corrections require a new commit and affected revalidation; never amend a published commit/tag. Local technical commit messages in English. Primary alone commits. Never stage game files, IDA databases, secrets, cache, test results, local mods or private RE notes.
- Production-equivalent DEV and Stable artifacts: same standard optimized release compilation, initialization, full intended functionality, checks, sandbox and security. No test-only compiler/runtime flags, mock data, forced hooks, privileged test API, test-only environment/launch options or bypasses in deployed artifacts. Isolated unit-test binaries are allowed, never installed. Verify actual builder profile semantics, not its name; do not assume `-Profile dev` is production-equivalent. If builder cannot produce compliant artifacts, fix within scope and verify or block deployment. Normal supported user settings are permitted, not special test overrides.
- Computer Use for in-game testing is prohibited unless the owner explicitly requests it for that task. Never suggest/recommend it, ask permission for it, or launch/control the game automatically (GUI, CLI launch, simulated input, scripts, MCP). No delegation or workaround. Provide Polish manual test steps instead; mark Testing until owner reports results. Static analysis, log reading, IDA MCP and isolated automated unit/regression tests remain allowed. If owner specifically authorizes in-game Computer Use, confine it to that task; authorization does not persist. Never fabricate results.
- After a successful production DEV or stable build, automatically install verified ModLoader artifacts into the intended authorized local game environment, preserve user settings/mods/saves and retain rollback. Do not touch a running game or the wrong branch; no forced shutdown. Prepare ordinary SDK-based test mods if useful, register them and remove only owned unchanged temporary files when no longer needed. No test mods in distribution. No automatically launching the game.
- Before each version build (DEV/stable), check current Steam `public` and `staging` metadata for App ID 5275590. Notify owner of new build IDs/manifest changes, record observations, investigate new authorized downloadable staging in isolation, prioritize public. No blind patch or claim of compatibility; do not block a verified public release solely because staging is inaccessible/incompatible, unless it affects public safety or required checks. A failed/unavailable check is not 'no change'; make it visible and do not claim freshness. Latest public verification is a stable gate. No background polling implied by skills.
- Support older builds as long as the shared implementation and verified function contracts allow it, without parallel legacy implementations or arbitrary count limits. Address/signature changes alone do not mandate dropping support. If an incompatible game function/API/structure used by ModLoader changes, retire affected older builds rather than maintain competing implementations; disable safely, remove obsolete code, record technical reason and last compatible ModLoader version, notify owner and update docs/Trello/Nexus on authorized release. Unused game API changes do not require retirement. Keep public Lua API stable where possible; game internal APIs are a separate contract.
- Never weaken production safety to pass a test. Preserve privacy, opt-in telemetry, fail-closed hooks, resource/rollback guarantees, thread safety, bounded resource use and no unnecessary per-frame work. Minimize dependencies and duplication. Remove dead code only after checking use. Keep local research/build records outside public packages.
- Definition of Done: implementation + relevant tests + current docs/SDK/changelog + applicable compatibility + both board updates or explicit pending external-sync status + required manual checks. Local implementation awaiting manual results is Testing, not Done. External Trello outages do not stop coding, but leave management sync pending and disclose. Stable release requires passing required product checks and accurate docs; never claim all work completed if a required step is pending. Published status only after destination verification.

## Routing and context budget

| Agent | Model | Effort | Scope |
| --- | --- | --- | --- |
| primary | gpt-6.2-sol | medium | Orchestration, integration, Git, deployment, external operations |
| economy | gpt-6-luna | max | Bounded searches, docs, status drafts, simple changes/tests |
| developer | gpt-6.1-terra | high | Bounded implementation and SDK/examples |
| engineer | gpt-6.2-sol | medium | Native and cross-component integration |
| expert | gpt-6.2-sol | high | Security, memory safety, difficult native regressions |

Use the cheapest capable role, not every role. Sol High ceiling; Luna Max exception. No Astra, Ultra, other model IDs or unauthorized effort. Verify effective role availability in the actual client; if unavailable, disclose, use an authorized available role only if justified. Model selection is not a token-savings guarantee. Simple tasks directly; use scripts for deterministic tasks. Diff/search/knowledge first; use narrow reads, cached evidence tied to exact inputs, and no repeated full-repo scans. Do not read all skills or all docs at startup. No nested agents. At most two active workers by default, three ceiling. Explicit file ownership, no overlapping writes, shared builds, installs or IDA operations. Escalate only as justified; pass existing evidence. Subagents must not commit, publish, operate Trello, deploy or launch the game. Primary reports real usage, not invented model telemetry.

## Skill dispatch (read only applicable files)

- `development-cycle`: substantive work and local version iteration; `documentation-sync`: any changed contract/behavior; `project-management`: meaningful progress on both boards.
- `release-management`: stable prepare/validate/publish/hotfix; `steam-build-monitor`: every new version build; `game-compatibility`: changed game build or hook contracts.
- `knowledge-management`: targeted knowledge reuse and RE records; `session-handoff`: resume or milestone; `regression-testing`: select/record checks.
- `local-deployment`: production artifact install; `manual-test-preparation`: test mods, Polish manual steps, cleanup.
- `sdk-development` and `sdk-developer-experience`: SDK/API or learning materials; `reverse-engineering`: IDA and verified native contracts.
- `code-review`, `security-audit`, `dependency-management`, `performance-analysis`: only relevant risk/change, not mandatory independent agents for every task.

Use actual version constants, root README, relevant SDK docs, existing test plans and RELEASING.md as starting points. `scripts/build.ps1`, `scripts/verify_release.py` and actual GitHub workflows determine supported commands. See `.agents/workflow/BOOTSTRAP.md` once at installation or when integration changes. Store local state in `.codex/state/` and cache in `.codex/cache/`; confirm ignored before writing. Do not place credentials there. Use existing equivalent knowledge docs instead of duplicates. Never load the whole private RE catalog unless genuinely required.

For local DEV/stable version builds follow `.agents/workflow/BUILD-CONTRACT.md` and the `version_build.py` gate after the intended local commit. Raw `-InstallToGame` is blocked. The version wrapper owns verified local installation. Do not treat the gate as runtime compatibility or manual test evidence.
