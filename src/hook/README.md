# Native Game Hook (`dt_hook.dll`)

`dt_hook.dll` is the x64 C++20 DLL injected into `dirttown.exe`. It provides:

- **Dynamic resource overlay**: intercepts the game's DIGP resource-open call and replaces manifest-listed paths with verified files from `mods/` (including staged `.zip` mod entries under `modloader/.runtime/zip-mods/`).
- **Sandboxed Lua 5.4 runtime**: executes `scripts/*.lua` for conflict-free resource/TOML patching (`dt.on_resource`, `dt.toml.*`), per-frame callbacks (`dt.events.on_frame`), fixed-timestep simulation ticks (`dt.events.on_tick`), native 84-action input & standalone hotkeys (`dt.input.*`), lifecycle events/timers/custom Event Bus (`dt.events.*`, `dt.time.*`), sandboxed per-mod JSON persistence (`dt.storage.*`), and (`v0.8.8-dev1`) world/camera/map/native-HUD APIs (`dt.world.*`, `dt.camera.*`, `dt.map.*`, `dt.hud.*`).
- **Native in-game UI & HUD bridge**: renders native-styled Dear ImGui Lua panels and resolution-anchored HUDs (`dt.ui.panel`), warm-paper toast notifications (`dt.notify`), an opt-in bottom-center Mod Toolbar, global UI visibility (`Ctrl+F11`), and in-game cursor mode (`Ctrl+F12` / `auto_cursor = true`).
- **Native in-game MODS panel & Welcome modal**: renders the warm-paper **MODS** panel inside the game's main menu (**Default Player Mode** + **`[x] Expert`** toggle unlocking **Diagnostics** and priority controls; toggle via the **MODS** button or `Ctrl+F10`), plus the native Welcome / What's New & opt-in telemetry dialog.
- **Runtime & parser diagnostics**: tracks per-resource read status (`NOT_ACCESSED`, `READ_OK`, `READ_ERROR`, `READ_OK_WITH_ERRORS`), dynamic override/fallback events, Lua errors, and `fatal:` UCRT messages referencing tracked resource paths.

## Source layout

- `state.hpp` — shared structs, constants, RVAs, and global state declarations (`namespace dt_hook`).
- `scanner.hpp` / `scanner.cpp` — PE64 `.text` fail-closed unique AOB pattern scanner and PE64 Import Address Table (IAT) resolver (`malloc` / `free`).
- `mod_storage.hpp` / `mod_storage.cpp` — sandboxed per-mod atomic JSON storage (`modloader/mod-data/<mod_id>.json`, 64 KiB cap, debounced auto-save + shutdown flush).
- `script_host.hpp` / `script_host.cpp` — sandboxed Lua 5.4.7 script VM, `dt.on_resource`, comment-preserving `dt.toml.*`, `dt.storage.*`, `dt.events.*` (frame, tick, lifecycle, timers, Custom Event Bus), `dt.time.*`, `dt.input.*`, `dt.notify`, and `dt.ui.*` panel/toolbar bridge.
- `sim_input_hook.cpp` — fail-closed `Sim::step` fixed-timestep tick hook, 84-action `InputSnapshot` evaluator, and `SDL_GetWindowFlags` cursor-mode gate (`Ctrl+F12` / `auto_cursor`).
- `world_hud_hook.cpp` — fail-closed world/weather/terrain (`height_at`), camera snapshot, map/minimap projection (`ImGui::Image` / `ImDrawList::AddImage`), and native HUD slot hooks (`vehicle_hud`, `mission_note`, `minimap`, `stick_card`, `brief`, `site_map`).
- `main.cpp` — `DllMain` and hook initialization thread.
- `metadata.cpp` — V6 manifest parser (`.runtime/active-mods.tsv`, including `SCRIPT`, `@zip/` sources, and onboarding metadata), pending config writer (`.runtime/pending-config.<PID>.tsv`), onboarding choice writer (`.runtime/onboarding-choice.<PID>.tsv`), and unified live log stream (`lua-log.<PID>.tsv`).
- `resource_hook.cpp` — DIGP resource-open hook, `GameByteString` replacement, Lua resource patching, and V4 status publisher (`.runtime/resource-api.<PID>.tsv`).
- `parser_hook.cpp` — `__stdio_common_vfprintf` hook for path-attributed `fatal:` messages.
- `ui_panel.cpp` — native Dear ImGui main menu **MODS** button, redesigned Player/Expert **MODS** panel, Welcome / opt-in telemetry modal, and `ImGui::Render()` frame/UI/HUD/toast/toolbar hook.
- `third_party/minhook/` — vendored MinHook 1.3.4 sources (BSD 2-Clause).
- `third_party/lua/` — vendored Lua 5.4.7 core sources (MIT, without `io`/`os`/`package`/`debug`).

## Supported executable

Hooks prefer exact offsets on the verified `dirttown.exe` build and otherwise resolve targets via fail-closed unique `.text` AOB scanning plus RIP-relative/IAT resolution (optional subsystems degrade independently without breaking Dynamic Overlay):

- Verified SHA-256: `d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898`
- Resource open RVA: `0x00D1B030` (unique `.text` AOB fallback)
- Allocator: PE64 IAT `api-ms-win-crt-heap-l1-1-0.dll` (`malloc` / `free`, with verified-build thunks `0x0123F298` / `0x0123F290`)
- ImGui frame hook: `ImGui::Render` `0x01181BF0` and `ImGui::GetIO` `0x01145620` (unique `.text` AOB fallback)
- Simulation tick hook: `Sim::step` `0x00BA9A70` (callsite `0x00268E85`, `g_sim_dt` `0x0147E170`)
- Native input hook: `InputSnapshot` check `0x0029AC30` (`ActionDesc[84]` `0x014A1C20`, `eval_binding_slot` `0x00293290`)
- In-game cursor mode: `SDL_GetWindowFlags` thunk `0x00D3E3A0` (mouse-grab focus gate `0x002702F3` / `0x002674E0`)
- World, camera, map & native HUD (`v0.8.8-dev1`): `height_at_grid` `0x0093B1A0`, camera dump block `0x0026B9D2`, native HUD renderers (`0x00CB1FC0` `seat`, `0x00C99920` `mission`, `0x00475820` `minimap`, `0x00CD4B10` `stick_card`, `0x00C4ED00` `brief`, `0x00C91590` `site_map`), `ImGui::SetNextWindowPos` `0x01149090`, `ImGui::End` `0x0117C970`, `ImGui::Image` `0x011DCE20`, `ImDrawList::AddImage` `0x011AA160` (all resolved via unique `.text` AOB)

## Runtime IPC & Storage

All transient IPC files live under `modloader/.runtime/` and are removed when the ModLoader session exits:

- `active-mods.tsv` — V6 session manifest written by ModLoader before injection.
- `hook-status.<PID>.tsv` — hook startup handshake.
- `resource-api.<PID>.tsv` — V4 live resource and parser status snapshot.
- `lua-log.<PID>.tsv` — session-bound live log stream for Lua scripts (`dt.log/warn/error`, runtime errors, vanilla pack patches) and `dt_hook` diagnostics, tailed into the ModLoader CLI and session log.
- `pending-config.<PID>.tsv` — config changes saved from the in-game **MODS** panel (`Save` or `Apply & Restart`).
- `onboarding-choice.<PID>.tsv` — immediate live sync for Welcome modal / `telemetry: on / off` choices (no restart required).
- `zip-mods/` — verified extracted staging root for direct `mods/*.zip` mods in Dynamic Overlay mode.

Persistent per-mod Lua storage (`dt.storage`) is written atomically to `modloader/mod-data/<mod_id>.json`.

## Building

Built via `scripts/build.ps1` with MinGW-w64 (`g++` / `gcc`, C++20) and statically linked runtimes (`-static -static-libgcc -static-libstdc++ -luser32 -lbcrypt`) so no MinGW runtime DLLs are required on the user's machine.
