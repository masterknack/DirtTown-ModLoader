# Native Game Hook (`dt_hook.dll`)

`dt_hook.dll` is the x64 C++20 DLL injected into `dirttown.exe`. It provides:

- **Dynamic resource overlay**: intercepts the game's DIGP resource-open call and replaces manifest-listed paths with verified files from `mods/`.
- **Sandboxed Lua 5.4 runtime & in-game UI**: executes `scripts/*.lua` for conflict-free resource/TOML patching (`dt.on_resource`, `dt.toml.*`), per-frame callbacks (`dt.events.on_frame`), and native-styled Dear ImGui panels (`dt.ui.panel`, toggle with `Ctrl+F11`).
- **Native in-game MODS panel**: renders the Load Order and Diagnostics tabs inside the game's Dear ImGui main menu (toggle with the **MODS** button or `Ctrl+F10`).
- **Runtime & parser diagnostics**: tracks per-resource read status (`NOT_ACCESSED`, `READ_OK`, `READ_ERROR`, `READ_OK_WITH_ERRORS`), dynamic override/fallback events, Lua errors, and `fatal:` UCRT messages referencing tracked resource paths.

## Source layout

- `state.hpp` — shared structs, constants, RVAs, and global state declarations (`namespace dt_hook`).
- `scanner.hpp` / `scanner.cpp` — PE64 `.text` fail-closed unique AOB pattern scanner and PE64 Import Address Table (IAT) resolver (`malloc` / `free`).
- `script_host.hpp` / `script_host.cpp` — sandboxed Lua 5.4.7 script VM, `dt.on_resource`, comment-preserving `dt.toml.*`, `dt.events.on_frame`, and `dt.ui.*` panel bridge.
- `main.cpp` — `DllMain` and hook initialization thread.
- `metadata.cpp` — V6 manifest parser (`.runtime/active-mods.tsv`, including `SCRIPT` rows), pending config writer (`.runtime/pending-config.<PID>.tsv`), and draft/profile state.
- `resource_hook.cpp` — DIGP resource-open hook, `GameByteString` replacement, Lua resource patching, and V4 status publisher (`.runtime/resource-api.<PID>.tsv`).
- `parser_hook.cpp` — `__stdio_common_vfprintf` hook for path-attributed `fatal:` messages.
- `ui_panel.cpp` — native Dear ImGui main menu button, MODS panel, and `ImGui::Render()` frame/UI hook for Lua panels.
- `third_party/minhook/` — vendored MinHook 1.3.4 sources (BSD 2-Clause).
- `third_party/lua/` — vendored Lua 5.4.7 core sources (MIT, without `io`/`os`/`package`/`debug`).

## Supported executable

Hooks prefer exact offsets on the verified `dirttown.exe` build and otherwise resolve `resource_open`, `ImGui::Render()`, and `ImGui::GetIO()` via fail-closed unique `.text` AOB scanning plus PE64 IAT `malloc`/`free` resolution (failing closed if a signature is missing or ambiguous):

- Verified SHA-256: `d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898`
- Resource open RVA: `0x00D1B030` (unique `.text` AOB fallback)
- Allocator: PE64 IAT `api-ms-win-crt-heap-l1-1-0.dll` (`malloc` / `free`, with verified-build thunks `0x0123F298` / `0x0123F290`)
- ImGui frame hook: `ImGui::Render` `0x01181BF0` and `ImGui::GetIO` `0x01145620` (unique `.text` AOB fallback)

## Runtime IPC

All transient IPC files live under `modloader/.runtime/` and are removed when the ModLoader session exits:

- `active-mods.tsv` — V6 session manifest written by ModLoader before injection.
- `hook-status.<PID>.tsv` — hook startup handshake.
- `resource-api.<PID>.tsv` — V4 live resource and parser status snapshot.
- `lua-log.<PID>.tsv` — session-bound live log stream for Lua scripts (`dt.log/warn/error`, runtime errors, vanilla pack patches) and `dt_hook` diagnostics, tailed into the ModLoader CLI and session log.
- `pending-config.<PID>.tsv` — config changes saved from the in-game MODS panel (`Save` or `Apply & Restart`).

## Building

Built via `scripts/build.ps1` with MinGW-w64 (`g++` / `gcc`, C++20) and statically linked runtimes (`-static -static-libgcc -static-libstdc++ -luser32 -lbcrypt`) so no MinGW runtime DLLs are required on the user's machine.
