# Native Game Hook (`dt_hook.dll`)

`dt_hook.dll` is the x64 C++20 DLL injected into `dirttown.exe`. It provides:

- **Dynamic resource overlay**: intercepts the game's DIGP resource-open call and replaces manifest-listed paths with verified files from `mods/`.
- **Native in-game MODS panel**: renders the Manage / Active / Diagnostics tabs inside the game's Dear ImGui main menu (toggle with the **MODS** button or `Ctrl+F10`).
- **Runtime & parser diagnostics**: tracks per-resource read status (`NOT_ACCESSED`, `READ_OK`, `READ_ERROR`, `READ_OK_WITH_ERRORS`), dynamic override/fallback events, and `fatal:` UCRT messages referencing tracked resource paths.

## Source layout

- `state.hpp` — shared structs, constants, RVAs, and global state declarations (`namespace dt_hook`).
- `script_host.hpp` / `script_host.cpp` — sandboxed Lua 5.4.7 script VM, `dt.on_resource`, and comment-preserving `dt.toml` patching API.
- `main.cpp` — `DllMain` and hook initialization thread.
- `metadata.cpp` — V6 manifest parser (`.runtime/active-mods.tsv`, including `SCRIPT` rows), pending config writer (`.runtime/pending-config.<PID>.tsv`), and draft/profile state.
- `resource_hook.cpp` — DIGP resource-open hook, `GameByteString` replacement, Lua resource patching, and V4 status publisher (`.runtime/resource-api.<PID>.tsv`).
- `parser_hook.cpp` — `__stdio_common_vfprintf` hook for path-attributed `fatal:` messages.
- `ui_panel.cpp` — native Dear ImGui main menu button and MODS panel.
- `third_party/minhook/` — vendored MinHook 1.3.4 sources (BSD 2-Clause).
- `third_party/lua/` — vendored Lua 5.4.7 core sources (MIT, without `io`/`os`/`package`/`debug`).

## Supported executable

All hooks fail closed unless the running `dirttown.exe` matches the verified SHA-256 and UI signatures:

- SHA-256: `d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898`
- Resource open RVA: `0x00D1B030`
- Allocator RVAs: `GameMalloc` `0x00123F298`, `GameFree` `0x00123F290`

## Runtime IPC

All transient IPC files live under `modloader/.runtime/` and are removed when the ModLoader session exits:

- `active-mods.tsv` — V6 session manifest written by ModLoader before injection.
- `hook-status.<PID>.tsv` — hook startup handshake.
- `resource-api.<PID>.tsv` — V4 live resource and parser status snapshot.
- `pending-config.<PID>.tsv` — config changes saved from the in-game MODS panel (`Save` or `Apply & Restart`).

## Building

Built via `scripts/build.ps1` with MinGW-w64 (`g++` / `gcc`, C++20) and statically linked runtimes (`-static -static-libgcc -static-libstdc++ -luser32 -lbcrypt`) so no MinGW runtime DLLs are required on the user's machine.
