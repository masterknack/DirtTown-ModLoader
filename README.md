# DirtTown ModLoader

Resource-replacement mod loader, native in-game **MODS** manager, and Steam session launcher for **Dirt Town Demo** on Windows.

- **Latest release:** [`v0.8.2`](https://github.com/masterknack/DirtTown-ModLoader/releases/tag/v0.8.2) — [Download latest release](https://github.com/masterknack/DirtTown-ModLoader/releases/latest)
- **Supported game & build:** Dirt Town Demo on Steam (Windows). Dynamic Overlay, live resource diagnostics, and the native in-game **MODS** panel require 64-bit Windows and the verified `dirttown.exe` build (`SHA-256: d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898`). On other builds, default launch falls back automatically to Archive Mode.
- **Documentation:** [Changelog](CHANGELOG.md) | [Hook details](hook/README.md) | [Release process](RELEASING.md)

## Screenshots

### In-game native MODS panel (Load Order & Diagnostics)
![In-game MODS panel](images/game_mod.png)

### Modded vehicle in Dirt Town Demo
![Modded vehicle in Dirt Town Demo](images/ingame_mod.png)

### CLI launcher output
![DirtTown ModLoader console](images/console.png)

## Quick Start (`v0.8.2`)

No Python installation is required to use the packaged executable.

1. Download **`DirtTown-ModLoader-v0.8.2.zip`** from [Releases](https://github.com/masterknack/DirtTown-ModLoader/releases/latest) (you can verify the download against `DirtTown-ModLoader-v0.8.2.zip.sha256`).
2. Extract **`modloader_dt.exe`** and the **`modloader/`** folder (which includes `modloader/dirt_town_mod_overlay.dll`) into your Dirt Town Demo installation folder, next to `dirttown.exe` and `data.pack`.
3. Close Dirt Town Demo if it is running (Steam itself can stay open).
4. Add a mod under `mods/` — either install a mod ZIP or create a starter mod from `data.pack`:
   ```powershell
   # Option A: install a mod ZIP package
   .\modloader_dt.exe --install-mod MyMod.zip

   # Option B: copy a real data.pack resource into a new starter mod
   .\modloader_dt.exe --create-mod BetterTruck --resource machines/truck.toml
   ```
   If you used Option B, edit `mods/BetterTruck/machines/truck.toml` and preview the result:
   ```powershell
   .\modloader_dt.exe --check-mods
   ```
5. Double-click **`modloader_dt.exe`** (or run `.\modloader_dt.exe`) to start Dirt Town Demo through Steam. On the supported `dirttown.exe` build with the hook DLL present, click **MODS** beside **Quit** (or press `Ctrl+F10` on the main menu) to open the in-game panel.

## Dynamic Overlay vs. Archive Mode

ModLoader supports two launch modes. Both apply exact-path replacements for files that already exist inside `data.pack`.

| Aspect | Dynamic Overlay | Archive Mode |
| :--- | :--- | :--- |
| **When selected** | Selected automatically on default launch when `modloader/dirt_town_mod_overlay.dll` is present, `dirttown.exe` matches the verified SHA-256, and `modloader/load-order.toml` does not save `overlay_mode = "ARCHIVE"`. Force with `--dynamic-overlay`. | Selected automatically on default launch if the hook DLL is missing, `dirttown.exe` is an unsupported build, or `overlay_mode = "ARCHIVE"` is saved. Force with `--archive-mode`. |
| **Writes to `data.pack` on disk?** | **No.** `data.pack` is validated and hashed, never copied or modified. Mod bytes are supplied from `mods/` at resource-open time by the hook. | **Yes (temporary).** With 1+ active overrides, builds `modloader/data.pack.staged`, backs up `data.pack` to `modloader/data.pack.original`, replaces `data.pack`, verifies hashes before Steam launches, and restores `data.pack` after a normal session. With 0 active overrides, starts vanilla without modifying `data.pack`. |
| **Disk writes under `modloader/`** | Writes session manifest, logs, status files, and reports under `modloader/`. | Writes staged/backup archive, `recovery-state.json`, session files, logs, and reports under `modloader/`. |
| **Restart required? (No live reload)** | **Yes.** Replacement happens only when the game opens a resource; already loaded/cached objects are not refreshed. Editing a mod file while the game runs triggers a SHA-256 mismatch fallback (`FALLBACK/PACK_FALLBACK`) to `data.pack` on the next read. Restart via ModLoader (or **Apply & Restart**) to apply edits. | **Yes.** `data.pack` is built before launch; edits to `mods/` require restarting through ModLoader (or **Apply & Restart**). |
| **Unsupported build / missing DLL** | On default launch, falls back to Archive Mode. With explicit `--dynamic-overlay`, refuses to launch if the hook DLL is missing; if the DLL exists on an unsupported `dirttown.exe`, the hook fails closed (`UNSUPPORTED_BUILD`) and the game runs vanilla without dynamic overrides. | Requires a compatible `data.pack`; other builds are not guaranteed. Live resource diagnostics and the native **MODS** panel are unavailable if the DLL is missing or the build is unsupported. |
| **Recovery if interrupted** | Not needed for `data.pack` because the archive was never modified. | Close the game, inspect with `--status`, and run `--recover` to restore `modloader/data.pack.original` to `data.pack`. |

## Common Player Workflows

### Install, structure, and preview mods

Mods live in `mods/<ModName>/` and mirror exact relative paths from `data.pack` (for example `.toml`, `.mesh`, `.png`, `.skin`, `.ttf`, `.wav`). Every non-manifest file in a mod must match an existing path in `data.pack`; mods cannot add new archive entries.

```text
mods/
  BetterTruck/
    mod.toml
    machines/
      truck.toml
```

Optional `mod.toml` fields:

```toml
[mod]
id = "better-truck"
name = "Better Truck"
version = "1.0.0"
author = "John Doe"
description = "Adjusts truck parameters."
enabled = true
priority = 10
```

```powershell
# Install a mod package from ZIP (validates paths, TOML syntax, and data.pack membership)
.\modloader_dt.exe --install-mod BetterTruck.zip

# Preview active mods, priority order, overrides, conflicts, and invalid disabled mods
.\modloader_dt.exe --check-mods
```

### Resolve conflicts and manage load order

When two active mods override the same `data.pack` path, the higher-priority mod wins.

- **In-game panel:** Open **MODS** (`Ctrl+F10` in the main menu) to toggle mods on/off, move priority **up** / **down** (top wins conflicts), inspect mod files and conflict winners, switch profiles or overlay mode, and click **Save** or **Apply & Restart**. If relaunch validation fails after **Apply & Restart**, ModLoader restores the previous `modloader/load-order.toml` automatically.
- **Command line:**
  ```powershell
  .\modloader_dt.exe --set-order BetterTruck BetterDozer
  .\modloader_dt.exe --disable-mod BetterDozer
  .\modloader_dt.exe --enable-mod BetterDozer
  ```

Central load order, saved `overlay_mode`, and saved `active_profile` are stored in `modloader/load-order.toml` (taking precedence over `enabled` and `priority` in individual `mod.toml` files).

### Use named profiles

Profiles select a subset of installed mod folders without editing each mod's `mod.toml`:

```powershell
.\modloader_dt.exe --create-profile VanillaPlus --mods BetterTruck
.\modloader_dt.exe --list-profiles
.\modloader_dt.exe --check-mods --profile VanillaPlus
.\modloader_dt.exe --profile VanillaPlus
```

Profile files are stored under `modloader/profiles/<Name>.toml`. Selecting a profile in the in-game **MODS** panel and saving persists `active_profile` for subsequent runs (overridden whenever `--profile` is passed on the CLI).

### Check status and diagnostics

```powershell
# Check game process, data.pack baseline fingerprint, last session, and recovery state
.\modloader_dt.exe --status

# Query live per-resource read status while the game is running
.\modloader_dt.exe --runtime-status

# Show and export the unified JSON report (saved at modloader/reports/mod-report-latest.json)
.\modloader_dt.exe --mod-report
.\modloader_dt.exe --mod-report .\my-report.json
```

**What diagnostics do and do not prove:**

- `READ_OK` confirms that the game's resource-open call succeeded; `OVERRIDDEN` (`MOD`) confirms that the hook installed verified mod bytes into the returned game buffer. **Neither event proves that the game parser accepted every field or produced the intended gameplay change.**
- The hook attaches after Steam starts `dirttown.exe`, so resources opened before attachment or never requested during the session remain `NOT_ACCESSED`.
- Parser diagnostics capture only formatted `fatal:` UCRT messages that contain an exact tracked resource path. No captured parser error does not prove a resource is valid.

### Recover after an interrupted session or game update

- **Interrupted Archive Mode session / failed launch:** If ModLoader stops while Steam or Dirt Town Demo may still be running, it preserves `modloader/data.pack.original` and `modloader/recovery-state.json` rather than modifying files under a running game. Close Dirt Town Demo, verify state with `.\modloader_dt.exe --status`, then run:
  ```powershell
  .\modloader_dt.exe --recover
  ```
  `--recover` verifies SHA-256 hashes before restoring and refuses to overwrite `data.pack` if it was modified externally.
- **Game update warning:** ModLoader records the accepted `data.pack` fingerprint in `modloader/game-archive.json` and warns if `data.pack` changes. After reviewing a game update and validating your mods, accept the new baseline:
  ```powershell
  .\modloader_dt.exe --accept-game-update
  ```

## CLI Reference

| Command / Flag | Description |
| :--- | :--- |
| `modloader_dt.exe` | Launch Dirt Town Demo through Steam using the resolved mode and profile |
| `--dynamic-overlay` / `--archive-mode` | Explicitly force Dynamic Overlay or Archive Mode |
| `--native-menu` / `--no-native-menu` | Enable (default) or disable the native **MODS** main-menu button and panel |
| `--check-mods` | Preview load order, active overrides, conflicts, and validation issues |
| `--install-mod ZIP` | Validate and extract a mod ZIP package into `mods/` |
| `--create-mod NAME --resource PATH` | Create a starter mod by copying an existing `data.pack` resource |
| `--set-order MOD [MOD ...]` | Set mod priority order in `modloader/load-order.toml` (highest priority first) |
| `--enable-mod NAME` / `--disable-mod NAME` | Enable or disable a mod |
| `--profile NAME` | Use `modloader/profiles/NAME.toml` for launch, `--build-only`, or `--check-mods` |
| `--list-profiles` / `--create-profile NAME --mods ...` | List or create named profiles |
| `--status` | Show game process, `data.pack` baseline, session, and recovery status |
| `--runtime-status [--pid PID]` | Query live per-resource hook status from a running session |
| `--mod-report [PATH] [--pid PID]` | Show and export the unified JSON diagnostics report |
| `--recover` | Restore `data.pack` from backup after an interrupted Archive Mode session |
| `--accept-game-update` | Validate and accept the current `data.pack` as the new baseline |
| `--unpack` / `--pack [--no-backup]` / `--valid` | Extract, repack, or validate `data.pack` |
| `--build-only` | Build `modloader/data.modded.pack` without launching or touching `data.pack` |
| `--steam-appid ID` / `--startup-timeout SEC` | Override Steam AppID detection or startup wait timeout (default: `60`s) |
| `--no-color` | Disable ANSI colored console output (also respects `NO_COLOR`) |

## Roadmap to v0.9.0

| Milestone | Status | Planned Scope |
| :--- | :--- | :--- |
| **`v0.8.2`** | Current release | Dynamic Overlay default, native Dear ImGui **MODS** panel, `load-order.toml`, `--install-mod`, `--set-order`, colored CLI, expanded `--mod-report`. |
| **`v0.8.3`** | Planned | Clean `modloader/` layout (`dt_hook.dll`, single `config.toml`, hidden `.runtime/` & `.state.json`, lock/log cleanup, `--debug` mode), modular project refactor, separate `win64` and `SDK` release profiles. |
| **`v0.8.4`** | Planned | Embedded sandboxed **Lua 5.4** runtime (`mods/<Mod>/scripts/*.lua`), conflict-free resource/TOML patching (`dt.on_resource`, `dt.toml.*`), capability probing (`dt.has`), and LuaLS type definitions. |
| **`v0.8.5`** | Planned | Byte-pattern (AOB) signature scanning for resilience across game updates; in-game Dear ImGui frame hook (`dt.ui.*` panels and HUD widgets during gameplay). |
| **`v0.8.6`** | Planned | Simulation tick hook (`dt.events.on_tick(dt)`) and safe input action queries (`dt.input.*`) after mapping game thread boundaries. |
| **`v0.9.0`** | Planned | First full **Modding SDK** (`DirtTown-ModLoader-SDK-v0.9.0.zip`): runtime vehicle/world/camera wrappers (`dt.vehicle.*`, `dt.world.*`), versioned Lua API documentation, and multi-mod SDK examples. |

## Development & Building from Source

Requires Python 3.11+ and MinGW-w64 (`gcc`, `g++`, `objdump`).

```powershell
# Run Python regression suite
python -m unittest discover -s tests -v

# Build executable, hook DLL, run C++ hook tests, and install into parent game folder
.\scripts\build-release.ps1 -InstallToGame
```

For hook internals and release packaging procedures, see [hook/README.md](hook/README.md) and [RELEASING.md](RELEASING.md).

## License

MIT License — Copyright (c) 2026 MasterKnack. See [LICENSE](LICENSE).
MinHook 1.3.4 is licensed under the BSD 2-Clause license ([LICENSE.txt](hook/third_party/minhook/LICENSE.txt)).
