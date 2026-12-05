# Native Game Hook (`dt_hook.dll`)

`dt_hook.dll` is the x64 C++20 DLL injected into `dirttown.exe`. It provides:

- **Dynamic resource overlay**: intercepts the game's DIGP resource-open call and replaces manifest-listed paths with verified files from `mods/` (including staged `.zip` mod entries under `modloader/.runtime/zip-mods/`).
- **Sandboxed Lua 5.4 runtime**: executes `scripts/*.lua` for conflict-free resource/TOML patching (`dt.on_resource`, `dt.toml.*`), per-frame callbacks (`dt.events.on_frame`), fixed-timestep simulation ticks (`dt.events.on_tick`), native game-action queries and standalone hotkeys (`dt.input.*`), lifecycle events/timers/custom Event Bus (`dt.events.*`, `dt.time.*`), sandboxed per-mod JSON persistence (`dt.storage.*`), and world, camera, map, and native HUD APIs (`dt.world.*`, `dt.camera.*`, `dt.map.*`, `dt.hud.*`).
- **Native in-game UI & HUD bridge**: renders native-styled Dear ImGui Lua panels and resolution-anchored HUDs (`dt.ui.panel`), warm-paper toast notifications (`dt.notify`), an opt-in bottom-center Mod Toolbar, global UI visibility (`Ctrl+F11`), and in-game cursor mode (`Ctrl+F12` / `auto_cursor = true`).
- **Native in-game MODS panel & Welcome modal**: renders the warm-paper **MODS** panel inside the game's main menu (**Default Player Mode** + **`[x] Expert`** toggle unlocking **Diagnostics** and priority controls; toggle via the **MODS** button or `Ctrl+F10`), plus the native Welcome / What's New & opt-in telemetry dialog.
- **Vehicle and entity APIs** give Lua live speed/RPM, local wheel-drive tuning, native delivery and placement, and shared machine snapshots.
- **Runtime & parser diagnostics**: tracks per-resource read status (`NOT_ACCESSED`, `READ_OK`, `READ_ERROR`, `READ_OK_WITH_ERRORS`), dynamic override/fallback events, Lua errors, and `fatal:` UCRT messages referencing tracked resource paths.

## Source layout

- `state.hpp` — shared structs, constants, RVAs, and global state declarations (`namespace dt_hook`).
- `scanner.hpp` / `scanner.cpp` — PE64 `.text` fail-closed unique AOB pattern scanner and PE64 Import Address Table (IAT) resolver (`malloc` / `free`).
- `mod_storage.hpp` / `mod_storage.cpp` — sandboxed per-mod atomic JSON storage (`modloader/mod-data/<mod_id>.json`, 64 KiB cap, debounced auto-save + shutdown flush).
- `script_host.hpp` / `script_host.cpp` — sandboxed Lua 5.4.7 script VM, `dt.on_resource`, comment-preserving `dt.toml.*`, `dt.storage.*`, `dt.events.*` (frame, tick, lifecycle, timers, Custom Event Bus), `dt.time.*`, `dt.input.*`, `dt.notify`, and `dt.ui.*` panel/toolbar bridge.
- `sim_input_hook.cpp` — fail-closed `Sim::step` fixed-timestep tick hook, native action sampler and trigger-event hook, and `SDL_GetWindowFlags` cursor-mode gate (`Ctrl+F12` / `auto_cursor`).
- `world_hud_hook.cpp` — fail-closed world/weather/terrain (`height_at`), camera snapshot, map/minimap projection (`ImGui::Image` / `ImDrawList::AddImage`), native minimap and vehicle HUD slots, vehicle lifecycle and tuning, and reversible weather and feature controls.
- `main.cpp` — `DllMain` and hook initialization thread.
- `metadata.cpp` — V6 manifest parser (`.runtime/active-mods.tsv`, including `SCRIPT`, `@zip/` sources, and onboarding metadata), pending config writer (`.runtime/pending-config.<PID>.tsv`), onboarding choice writer (`.runtime/onboarding-choice.<PID>.tsv`), and unified live log stream (`lua-log.<PID>.tsv`).
- `resource_hook.cpp` — DIGP resource-open hook, `GameByteString` replacement, Lua resource patching, and V4 status publisher (`.runtime/resource-api.<PID>.tsv`).
- `parser_hook.cpp` — `__stdio_common_vfprintf` hook for path-attributed `fatal:` messages.
- `ui_panel.cpp` — native Dear ImGui main menu **MODS** button, redesigned Player/Expert **MODS** panel, Welcome / opt-in telemetry modal, and `ImGui::Render()` frame/UI/HUD/toast/toolbar hook.
- `third_party/minhook/` — vendored MinHook 1.3.4 sources (BSD 2-Clause). The local trampoline patch skips decoding the first instruction after the copied prologue, which the CPU executes at its original address.
- `third_party/lua/` — vendored Lua 5.4.7 core sources (MIT, without `io`/`os`/`package`/`debug`).

## Supported executable

Dirt Town Steam build `27140130` (App ID `5275590`, Windows x64) was verified for ModLoader `v0.8.9`.

- Executable SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`.
- Resource open resolves at RVA `0x012D0480` with the allocator resolved through the PE64 import table.
- ImGui frame callbacks use `ImGui::Render` at RVA `0x017A1FB0`. The simulation hook uses `Sim::step` at RVA `0x010EA520`.
- The build exposes 102 native game actions. The action sampler combines held bindings with native keyboard and button events, so brief trigger presses reach Lua frame and tick callbacks.
- The wheel-drive solver consumes per-step copies of the active vehicle's drive settings before submitting forces to Jolt. Placement and return use native machine lifecycle paths on the simulation thread.

On a different executable, compatible resource hooks resolve through unique PE64 `.text` signatures and IAT checks. Optional engine hooks validate their own build and call sites before enabling Lua capabilities. Unverified hooks stay disabled.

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
