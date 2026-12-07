# DirtTown ModLoader

> [!WARNING]
> **Work in progress (WIP).** DirtTown ModLoader is under active development. You may encounter bugs, and many planned features are not yet available.

Resource-replacement and sandboxed Lua 5.4 mod loader, native in-game **MODS** manager, and Steam session launcher for **Dirt Town** on Windows.

- **Version documented** `v0.8.13`. [GitHub Releases](https://github.com/masterknack/DirtTown-ModLoader/releases) · [Nexus Mods](https://www.nexusmods.com/dirttown/mods/9)
- **Release packages:**
  - **Players (Windows x64):** `DirtTown-ModLoader-v0.8.13-win64.zip`
  - **Mod creators (SDK, without examples):** `DirtTown-ModLoader-SDK-v0.8.13.zip`
  - **Mod creators (SDK, with examples):** `DirtTown-ModLoader-SDK-Examples-v0.8.13.zip`
- **Verified Steam releases:** Dirt Town for Windows x64, App ID `5275590`, builds **`27184849`** and **`27140130`**. On later builds, `--diagnose-build` and fail-closed external compatibility profiles (`modloader/compat/<sha256>.json`) streamline updates, Dynamic Overlay requires matching resource signatures, and optional engine APIs activate only when their checks pass. Default launch falls back to Archive Mode if the resource hook is unavailable.
- **Documentation:** [Changelog](CHANGELOG.md) | [Security Policy](SECURITY.md) | [Hook details](src/hook/README.md) | [Modding SDK](sdk/README.md) | [Capabilities & Compatibility](sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md) | [SDK Design](sdk/DESIGN.md) | [Release process](RELEASING.md) | [Public Roadmap](https://trello.com/b/QNx3hvY7/dirttown-modloader-public-roadmap)

## What's new in 0.8.13

- **Circular Site Map HUD API (`site_minimap`):** Live frame-1 topographic map & `site_map` texture capture (`dt.map.textures()`, `dt.map.markers()`), `frameless = true` HUD overlay panels, and `ui.map_circle(id, opts)` featuring exact Sutherland-Hodgman map-bounds polygon clipping (zero UV edge stretching or lens distortion), 360° compass ring, optional top clock pill, and live player/vehicle markers.
- **Native Vehicle Seat Switching (`vehicle_seat`):** Adds `dt.vehicle.enter(id, seat?, instant?)` and `dt.vehicle.exit()` using native driver (`Sim::enter_machine` / `Sim::exit_to_walker`) and passenger seats across all drivable machines (`seats` / `drivable` snapshot fields via `Sim::can_enter_machine`), with an instant camera cut (`instant = true`, `Sim + 0x345E5`) that eliminates cross-map camera glide on Steam build `27184849`.
- **Analog Vector Canvas (`ui.canvas` v2):** Expands `ui.canvas` (up to 512 commands) with smooth `"circle"`, `"ring"`, `"arc"` (clockwise degrees from 12 o'clock), `"tri"`, `"clear"`, and `"left"`/`"center"`/`"right"` text alignment.
- **Engine, UI & Stability Fixes:** Restores the `vehicle_hud` native HUD slot on Steam build `27184849` (all `11/11` native HUD slots active), clips `ui.selectable` mouse hit-testing inside `ui.begin_scroll` viewports, prevents D3D12 `0x887A0006` GPU crashes after clicking **Leave site**, fixes frame-1 `site_map` terrain colors, and surfaces native `fatal:` log lines cleanly in ModLoader's console and session report. [Capabilities & compatibility matrix](sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md)

## Screenshots

### In-game ESC pause menu → MODS (with Auto-Update, Gear Config & Compact HUD)
![In-game ESC pause menu and MODS panel](assets/images/mods_esc_menu.png)

### MODS list and per-mod configuration

| MODS list | Per-mod configuration |
| --- | --- |
| ![Enabled mods in the MODS list](assets/images/mods_list.png) | ![Trainer configuration in MODS](assets/images/mods_config.png) |

## Quick Start

No Python installation is required to use the packaged executable.

1. Download **`DirtTown-ModLoader-v0.8.12-win64.zip`** and verify it against the accompanying `.sha256` file. [GitHub Releases](https://github.com/masterknack/DirtTown-ModLoader/releases)
2. Extract **`modloader_dt.exe`** and the **`modloader/`** folder (which includes `modloader/dt_hook.dll`) into your Dirt Town Steam installation folder, next to `dirttown.exe` and `data.pack`.
   - *Upgrading from `v0.8.2`?* Remove the old `modloader/dirt_town_mod_overlay.dll`. Existing `modloader/load-order.toml` and `modloader/game-archive.json` files are migrated automatically to `modloader/config.toml` and hidden `modloader/.state.json`.
3. Close the game if it is running (Steam itself can stay open).
4. Add a mod under `mods/` — either install a mod ZIP or create a starter mod from `data.pack`:
   ```powershell
   # Option A: install a mod ZIP package (supports file overrides and/or Lua scripts)
   .\modloader_dt.exe --install-mod MyMod.zip

   # Option B: copy a real data.pack resource into a new starter mod
   .\modloader_dt.exe --create-mod BetterTruck --resource machines/truck.toml
   ```
   If you used Option B, edit `mods/BetterTruck/machines/truck.toml` and preview the result:
   ```powershell
   .\modloader_dt.exe --check-mods
   ```
5. Double-click **`modloader_dt.exe`** (or run `.\modloader_dt.exe`) to start the game through Steam. On a supported `dirttown.exe` build with the hook DLL present, click **MODS** beside **Quit** on the main menu (or click **MODS** inside the in-game **ESC** pause menu, or press `Ctrl+F10`) to manage mods, click **`⚙ CONFIG`** on compatible mods, or toggle Auto-Update and Telemetry.

## Official Mods

Standalone mods maintained by the DirtTown ModLoader project. Download the mod ZIP, put it in `<Dirt Town>/mods/` without extracting it, and launch the game through `modloader_dt.exe`.

| Mod | What it adds | Minimum ModLoader | Links |
| --- | --- | --- | --- |
| Dirt Town Trainer | In-game controls for player movement, vehicles, weather, and HUD. | 0.8.12 (0.8.13 recommended) | [Details](https://github.com/masterknack/DirtTown-Trainer) · [Download ZIP](https://github.com/masterknack/DirtTown-Trainer/releases/download/v1.0.1/DirtTown-Trainer-1.0.1.zip) · [Nexus Mods](https://www.nexusmods.com/dirttown/mods/74) |
| Vehicle Dashboard | Analog speed, RPM, and simulated fuel gauges, plus an odometer and engine-hour meter. | 0.8.13 | [Details](https://github.com/masterknack/DirtTown-Dashboard) · [Download ZIP](https://github.com/masterknack/DirtTown-Dashboard/releases/download/v1.0.0/DirtTown-VehicleDashboard-1.0.0.zip) · [Nexus Mods](https://www.nexusmods.com/dirttown/mods/94) |
| Quick Switch | Switch between drivable vehicles with Tab or Shift+Tab. | 0.8.13 | [Details](https://github.com/masterknack/DirtTown-QuickSwitch) · [Download ZIP](https://github.com/masterknack/DirtTown-QuickSwitch/releases/download/v1.0.0/DirtTown-QuickSwitch-1.0.0.zip) · [Nexus Mods](https://www.nexusmods.com/dirttown/mods/95) |
| Circle Minimap | Customizable circular terrain map with a compass, vehicles, and waypoints. | 0.8.13 | [Details](https://github.com/masterknack/DirtTown-CircleMinimap) · [Download ZIP](https://github.com/masterknack/DirtTown-CircleMinimap/releases/download/v1.0.0/DirtTown-CircleMinimap-1.0.0.zip) · [Nexus Mods](https://www.nexusmods.com/dirttown/mods/93) |

These mods require native Lua gameplay or HUD capabilities on a supported Steam build. Archive Mode alone is not enough. See each mod's release notes for compatibility details.

## Dynamic Overlay vs. Archive Mode

ModLoader supports two launch modes. Both apply exact-path replacements for files in the current `data.pack`. **Dynamic Overlay** also executes sandboxed **Lua 5.4** resource patch scripts (`mods/<ModName>/scripts/*.lua`).

If a replacement target is missing, both launch modes report the mod and path and skip that entire mod for the session, including its Lua scripts. Compatible mods still load and the saved enabled state stays the same. `--check-mods` reports a missing target in an enabled, selected mod as an error. An invalid or unreadable `data.pack` prevents startup.

| Aspect | Dynamic Overlay | Archive Mode |
| :--- | :--- | :--- |
| **When selected** | Selected automatically on default launch when `modloader/dt_hook.dll` is present, `dirttown.exe` matches the verified SHA-256 (or passes fail-closed AOB + IAT scanning), and `modloader/config.toml` does not save `overlay_mode = "ARCHIVE"`. Force with `--dynamic-overlay`. | Selected automatically on default launch if the hook DLL is missing, `dirttown.exe` is an unsupported build, or `overlay_mode = "ARCHIVE"` is saved. Force with `--archive-mode`. |
| **Writes to `data.pack` on disk?** | **No.** `data.pack` is validated and hashed, never copied or modified. Mod bytes (and Lua patches) are supplied at resource-open time by the hook. | **Yes (temporary).** With 1+ active file overrides, builds `modloader/data.pack.staged`, backs up `data.pack` to `modloader/data.pack.original`, replaces `data.pack`, verifies hashes before Steam launches, and restores `data.pack` after a normal session. With 0 active overrides, starts vanilla without modifying `data.pack`. |
| **Lua 5.4 script mods** | **Supported.** Sandboxed Lua 5.4.7 scripts patch resources from `data.pack` or `mods/` in load-order sequence (lowest priority first, `#1` last), run fixed-timestep simulation (`dt.events.on_tick`), lifecycle events/timers, cross-mod Event Bus (`dt.events.emit`), persistent per-mod storage (`dt.storage`), action & hotkey queries (`dt.input.*`), and native-styled in-game UI/HUD panels (`dt.ui.panel` with `anchor`, `dt.notify()`, opt-in Mod Toolbar, `Ctrl+F11` global toggle, `Ctrl+F12` cursor mode, per-panel `hotkey` & `auto_cursor`). | **Not supported** (logs a warning if active Lua scripts are present). |
| **Disk writes under `modloader/`** | Keeps transient IPC/session files in hidden `modloader/.runtime/` (removed on clean exit) and `modloader/last.log` (removed on clean non-debug exit). | Also writes temporary staged/backup archive and `recovery-state.json` under `modloader/` while active, removing them after normal restore. |
| **Restart required? (No live reload)** | **Yes.** Replacement and Lua patching happen when the game opens a resource; already loaded/cached objects are not refreshed. Editing a mod file while the game runs triggers a SHA-256 mismatch fallback (`FALLBACK/PACK_FALLBACK`) to `data.pack` on the next read. Restart via ModLoader (or **Apply & Restart**) to apply edits. | **Yes.** `data.pack` is built before launch; edits to `mods/` require restarting through ModLoader (or **Apply & Restart**). |
| **Unsupported build / missing DLL** | On default launch, falls back to Archive Mode. With explicit `--dynamic-overlay`, refuses to launch if the hook DLL is missing; if the DLL exists on an unsupported `dirttown.exe`, the hook fails closed (`UNSUPPORTED_BUILD`) and the game runs vanilla without dynamic overrides. | Requires a compatible `data.pack`; other builds are not guaranteed. Live resource diagnostics and the native **MODS** panel are unavailable if the DLL is missing or the build is unsupported. |
| **Recovery if interrupted** | Not needed for `data.pack` because the archive was never modified. | Close the game, inspect with `--status`, and run `--recover` to restore `modloader/data.pack.original` to `data.pack`. |

## Common Player Workflows

### Install, structure, and preview mods

Mods live in `mods/<ModName>/` **or directly as `mods/<ModName>.zip` archives** (no manual extraction required) and can contain:
- **Exact-path file overrides** mirroring `data.pack` (for example `.toml`, `.mesh`, `.png`, `.skin`, `.ttf`, `.wav`), and/or
- **Sandboxed Lua 5.4 scripts** under `scripts/*.lua` that patch TOML or text resources dynamically without replacing whole files.

```text
mods/
  BetterTruck/
    mod.toml
    machines/
      truck.toml
  ExampleLuaPatch/
    mod.toml
    scripts/
      init.lua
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
# Install a mod package from ZIP (validates paths, TOML syntax, Lua scripts, and data.pack membership)
.\modloader_dt.exe --install-mod BetterTruck.zip

# Preview active mods, priority order, overrides, Lua scripts, conflicts, and invalid disabled mods
.\modloader_dt.exe --check-mods
```

### Lua 5.4 script patching (Dynamic Overlay)

Lua scripts run inside an embedded, statically linked **Lua 5.4.7** sandbox in `dt_hook.dll` (no `io`, `os`, `package`, `debug`, `load`, or binary bytecode; 8 MiB memory cap; 2M instruction cap per call; per-mod error isolation).

```lua
if not dt.has("toml_patch") then return end

dt.on_resource("machines/truck.toml", function(ctx)
    local text = dt.toml.mul(ctx.text, "drive.engine_torque", 1.35)
    text = dt.toml.set(text, "body.color", { 0.14, 0.48, 0.90 })
    return text
end)
```

See [sdk/README.md](sdk/README.md), [sdk/lua/dt.lua](sdk/lua/dt.lua), and [sdk/examples/lua_patch/](sdk/examples/lua_patch/) for full API docs and IDE autocomplete stubs.

### Resolve conflicts and manage load order

When two active mods override the same `data.pack` path, the higher-priority mod wins. Lua resource hooks chain deterministically from lowest priority to highest priority so `#1` has final say.

- **In-game panel:** Open **MODS** from the main menu, the in-game **ESC** pause menu, or `Ctrl+F10`. By default it opens in a clean **Player Mode** (warm-paper theme matching Dirt Town's Settings UI) where you can toggle mods on/off, open per-mod settings via the gear **`⚙ CONFIG`** button on compatible mods, switch profiles, toggle `telemetry: on / off` and `auto-update: on / off`, inspect any flagged issues, and click **Apply & Restart** (or **Save for restart** during gameplay). Enable **`[x] Expert`** in the header to unlock the **Diagnostics** tab, priority reordering (`#1` / **Up** / **Down** — top wins conflicts), expandable mod files & Lua scripts, conflict details, overlay/debug/update-channel switches, and **Save** / **Reset**. If relaunch validation fails after **Apply & Restart**, ModLoader restores the previous configuration automatically.
- **Command line:**
  ```powershell
  .\modloader_dt.exe --set-order BetterTruck BetterDozer
  .\modloader_dt.exe --disable-mod BetterDozer
  .\modloader_dt.exe --enable-mod BetterDozer
  ```

Central load order, saved `overlay_mode`, `active_profile`, and `debug` are stored in `modloader/config.toml` (taking precedence over `enabled` and `priority` in individual `mod.toml` files).

### Use named profiles

Profiles select a subset of installed mod folders without editing each mod's `mod.toml`:

```powershell
.\modloader_dt.exe --create-profile VanillaPlus --mods BetterTruck
.\modloader_dt.exe --list-profiles
.\modloader_dt.exe --check-mods --profile VanillaPlus
.\modloader_dt.exe --profile VanillaPlus
```

Profile files are stored under `modloader/profiles/<Name>.toml`. Selecting a profile in the in-game **MODS** panel and saving persists `active_profile` for subsequent runs (overridden whenever `--profile` is passed on the CLI).

### Check status, debug mode, and diagnostics

```powershell
# Process, data.pack baseline, session, and recovery state
.\modloader_dt.exe --status

# Query live per-resource read status while the game is running
.\modloader_dt.exe --runtime-status

# Generate a unified JSON report (saved to modloader/reports/mod-report-latest.json)
.\modloader_dt.exe --mod-report

# Launch with persistent rotated logs and automatic final report saving
.\modloader_dt.exe --debug

# Diagnose dirttown.exe hook compatibility on a new Steam build
.\modloader_dt.exe --diagnose-build

# Manually accept a validated data.pack baseline (clean Steam updates now auto-refresh automatically)
.\modloader_dt.exe --accept-game-update
```

By default (`debug = false`), normal sessions write to a transient `modloader/last.log` (deleted on clean exit with no warnings or errors) and skip auto-saving `mod-report-latest.json` unless errors occur or `--mod-report` is invoked. Enable debug mode via `--debug`, `debug = true` in `modloader/config.toml`, or the **debug: on / off** toggle in **MODS → Diagnostics**.

**Limits of diagnostics:** Resource hook diagnostics (`READ_OK`, `READ_ERROR`, `NOT_ACCESSED`, `FALLBACK/PACK_FALLBACK`) and parser-error capture prove whether the game opened a tracked resource, whether its bytes were supplied from `mods/` or patched by Lua or fell back to `data.pack`, and whether a narrow `fatal:` parser message named that resource. A `READ_OK` alone does **not** prove that the game applied every modified field visually or in gameplay — always verify the actual in-game behavior.

When launched with `--no-telemetry` or `DT_NO_TELEMETRY`, MODS shows **Telemetry: off (launch override)**. Apply & Restart keeps that override for the current launcher process. The saved preference takes effect the next time ModLoader starts without the override.

### Send a bug report

In **MODS → Report an issue**, choose a category and preview the version and optional diagnostic counters. **Open GitHub draft** sends the preview to the project's issue form in your browser. Sign in, add the steps to reproduce the problem, and submit the issue there. Reports on GitHub are public.

### Update ModLoader

Run the installed `modloader_dt.exe` from the Dirt Town folder. The updater checks official GitHub Releases. Automatic updates start off and the Stable channel skips prereleases.

```powershell
.\modloader_dt.exe --check-update
.\modloader_dt.exe --update
.\modloader_dt.exe --auto-update on
.\modloader_dt.exe --auto-update off
.\modloader_dt.exe --update-channel dev
.\modloader_dt.exe --update-channel stable
```

Automatic checks run before launching the game (applying verified updates and relaunching cleanly) and can also be toggled live via **`AUTO-UPDATE: ON / OFF`** in the in-game **MODS** panel. If installation is interrupted, the launcher uses the staged backup to restore the previous pair on its next normal run.

### Recover after an interrupted Archive Mode session

If the launcher or PC stops unexpectedly during an Archive Mode session, `modloader/data.pack.original` and `modloader/recovery-state.json` remain on disk so the original archive can be restored:

```powershell
# 1. Close Dirt Town completely
# 2. Check recovery state
.\modloader_dt.exe --status

# 3. Restore original data.pack and clean up temporary archive files
.\modloader_dt.exe --recover
```

If Steam refuses to launch, the game exits immediately, or the session fails in Archive Mode, ModLoader automatically restores `data.pack` when the game is not running. If `data.pack` was modified externally or you want a fresh baseline after a Steam update, verify game files in Steam and run `.\modloader_dt.exe --accept-game-update`.

### Archive and launch utilities

```powershell
# Explicitly choose launch mode or disable the native in-game MODS menu
.\modloader_dt.exe --dynamic-overlay
.\modloader_dt.exe --archive-mode
.\modloader_dt.exe --no-native-menu

# Build a modded archive without launching Steam (writes modloader/data.pack.modded)
.\modloader_dt.exe --build-only

# Unpack, validate, or repack data.pack directly
.\modloader_dt.exe --unpack
.\modloader_dt.exe --valid
.\modloader_dt.exe --pack
```

Run `.\modloader_dt.exe --help` for the full list of CLI flags.

## Known Issues & Limitations

- **Multiplayer:** Full multiplayer compatibility for Lua mods is not currently supported. Network-related capabilities are under development and will be introduced gradually as safe integration points are verified.
- **Vehicle lifecycle:** Vehicle spawning and removal are currently designed for local gameplay sessions. Vehicle persistence depends on the native game's save mechanisms; session-scoped vehicle IDs do not persist across map reloads.
- **Vehicle persistence:** 0.8.11 corrects native ownership for newly placed vehicles in solo play. The multiplayer reload report remains open. See [Issue #2](https://github.com/masterknack/DirtTown-ModLoader/issues/2).
- **SDK & API scope in 0.8.13:** Circular site-map HUD rendering (`site_minimap`), frameless HUD panels, `ui.canvas` v2 vector gauge primitives, instant vehicle seat switching (`vehicle_seat`), on-foot Fly/No Clip, seated vehicle teleport, live top-speed tuning (50–150%), interactive heightmap teleport, Bandvagn paint, and gear-icon settings (`dt.config`) are verified on Steam build `27184849`. Physical wind, vehicle repair/refuelling/upright, disk PNG/JPG GPU textures, and multiplayer mod actions remain deferred. See [Capabilities & Compatibility](sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md).

For current bug reports and feature requests, see [GitHub Issues](https://github.com/masterknack/DirtTown-ModLoader/issues). Follow planned improvements and development progress on the [Public Roadmap](https://trello.com/b/QNx3hvY7/dirttown-modloader-public-roadmap).

## Privacy, Crash Reporting & Telemetry

DirtTown ModLoader includes **strictly opt-in** anonymous crash reporting and lightweight technical telemetry powered by **Sentry** (`sentry-sdk`).

- **Opt-in inside the game (off by default):** Telemetry starts **disabled by default**. On your first launch of `v0.8.7+`, Dirt Town's Main Menu displays a native in-game **Welcome / What's New** dialog with an optional crash-reporting checkbox (pre-checked as a convenience and clearly marked optional). Nothing is sent unless you click **Continue** with the checkbox enabled.
- **What is collected (only if you opt in):**
  - Unhandled ModLoader Python exceptions and internal `dt_hook.dll` errors (deduplicated, capped at 5 per session; player Lua mod script errors are **not** sent).
  - Anonymous Release Health session status (crash-free session rate per ModLoader version) and local breadcrumbs attached only when an error occurs (zero performance-transaction quota burn).
  - Non-identifying technical metadata: ModLoader version, Windows version, build compatibility status (`verified-hash` / `aob-scan`), and aggregate counts (number of active mods, `.zip` mods, and Lua scripts).
- **What is NEVER collected:**
  - No Steam IDs, account names, IP user profiles (`data_collection={"user_info": False}`), machine hostnames (`server_name` stripped), OS usernames (paths are scrubbed to `C:\Users\<user>`), mod names, or game saves.
- **How to disable or change your preference at any time:**
  - Toggle **`telemetry: on / off`** directly in the in-game **MODS** panel header (or under **MODS → Diagnostics** in Expert mode — takes effect immediately, no restart required),
  - Set `crash_reporting = false` under `[modloader]` in `modloader/config.toml`,
  - Pass `--no-telemetry` on the command line, or
  - Set the environment variable `DT_NO_TELEMETRY=1`.
- **Note on the Sentry DSN:** The DSN embedded in ModLoader is a public, write-only ingest endpoint (it cannot read issues or access account settings) and can be overridden via `DT_SENTRY_DSN` for custom builds or forks.

## Roadmap to v0.9.0

Follow the [DirtTown-ModLoader Public Roadmap](https://trello.com/b/QNx3hvY7/dirttown-modloader-public-roadmap) for planned features and development progress.

| Milestone | Status | Scope |
| :--- | :--- | :--- |
| **`v0.8.11`** | Released | Local Trainer, selected native player and vehicle APIs, part paint, precipitation controls, and incompatible mod handling. |
| **`v0.8.12`** | Released | Steam build `27184849` port & game-build compatibility layer, ESC pause menu **MODS**, gear-icon per-mod settings (`dt.config`), pre-launch Auto-Update, complete `ui_widgets` library + dynamic heightmap images, Fly/No Clip, vehicle teleport, live top speed, and `[compatibility]` manifest validation. |
| **`v0.8.13`** | Released | Circular topographic HUD map API (`site_minimap`, `ui.map_circle`, `frameless = true`), `ui.canvas` v2 gauge primitives, instant vehicle seat switching (`vehicle_seat` + instant camera snap), `11/11` native HUD slot restoration, scroll hit-test clipping, D3D12 map-texture lifecycle fix, and `fatal:` error forwarding. |
| **`v0.8.14`** | Planned | [Initial additive mod support](https://trello.com/c/0aoG1jWd): prove one new machine variant with its own ID and a separate catalog entry, using stock assets. Verify installation, discovery, use, save/reload and safe disabling. Other content types are follow-ups, not a release promise. |
| **`v0.9.0`** | Planned | First full Modding SDK release (`DirtTown-ModLoader-SDK-v0.9.0.zip`), freezing verified API contracts, full in-panel compatibility checks, beginner quick-start, and multi-mod examples. |

See [CHANGELOG.md](CHANGELOG.md) for released changes and [sdk/DESIGN.md](sdk/DESIGN.md) for the detailed capability table and safety contracts. Planned scope may change based on technical findings.

## Development & Building from Source

Requires Python 3.11+ and MinGW-w64 (`gcc`, `g++`, `objdump`).

```powershell
# Run Python regression suite
$env:PYTHONPATH = "src;."
python -m unittest discover -s tests/python -v

# Build dev binaries, run native C++ hook tests, and install into parent game folder
.\scripts\build.ps1 -Profile dev -InstallToGame

# Package Windows x64 + SDK (without examples) + SDK (with examples)
.\scripts\build.ps1 -Profile release-win64 -Package -Tag v0.8.13
.\scripts\build.ps1 -Profile sdk -Package -Tag v0.8.13
.\scripts\build.ps1 -Profile sdk-examples -Package -Tag v0.8.13
```

For hook internals, build/packaging profiles, and release procedures, see [src/hook/README.md](src/hook/README.md), [RELEASING.md](RELEASING.md), and [sdk/README.md](sdk/README.md).

## License

MIT License — Copyright (c) 2026 MasterKnack. See [LICENSE](LICENSE).
MinHook 1.3.4 is licensed separately under the BSD 2-Clause license ([LICENSE.txt](src/hook/third_party/minhook/LICENSE.txt)).
Lua 5.4.7 is licensed separately under the MIT license ([LICENSE.txt](src/hook/third_party/lua/LICENSE.txt)).
