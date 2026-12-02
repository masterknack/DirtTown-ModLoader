# DirtTown ModLoader

## Description

DirtTown ModLoader lets you install resource-replacement mods for **Dirt Town Demo**. It supplies mod files directly at load time with Dynamic Overlay on the supported game build (or applies them to `data.pack` in Archive Mode with `--archive-mode`), starts the game through Steam, and restores the original archive after the game closes. The current release is **0.8.2**.

[Download the latest release](https://github.com/masterknack/DirtTown-ModLoader/releases/latest)

See the [changelog](CHANGELOG.md) for changes and fixes by version.

## Screenshots

### In-game native MODS panel (Load Order & Diagnostics)
![In-game native MODS panel](images/game_mod.png)

### Modded vehicle loaded in-game (custom dozer blade & TOML override)
![Modded vehicle in Dirt Town Demo](images/ingame_mod.png)

### Colorized CLI launcher & live hook handshake
![DirtTown ModLoader console output](images/console.png)

## Features

- Preview enabled mods, effective overrides, conflicts, and the winning mod before launching.
- Create a starter mod by copying any selected resource from `data.pack` into a new mod folder.
- Use named profiles to select a set of mods without editing each mod's manifest.
- See game, archive, last-session, and recovery status from the command line.
- Verify the activated archive and every winning mod resource before asking Steam to start the game.
- Export a combined per-mod and per-resource report with archive, hook, read, and parser-diagnostic status.
- Track live resource reads and matching parser diagnostics through the game's internal resource API; query them with `--runtime-status`.
- Enable, disable, reorder (`--set-order`), or install mods from ZIP archives (`--install-mod`) from the command line, and create profiles without hand-editing TOML files.
- Warn when `data.pack` differs from the last accepted fingerprint, which may indicate a game update.
- Replace existing text and binary resources, including TOML, mesh, image, font, and sound files.
- Resolve conflicts between mods with configurable priorities.
- Show a native **MODS** button beside **Quit** in the game's main menu that opens an in-game Dear ImGui panel with a **Load Order** manager (toggle mods ON/OFF, reorder priority, inspect mod metadata and files, switch profiles and overlay mode, preview conflicts, **Save**, and **Apply & Restart** with automatic rollback on invalid relaunches) and a **Diagnostics** tab showing live read results and parser diagnostics.
- Use ANSI colorized CLI output on interactive terminals (with `--no-color` and `NO_COLOR` opt-out; log files remain plain text).
- Filter the in-game resource list by read errors, unused resources, and successful reads; scroll natively through large lists.
- Launch the game through Steam and restore the original `data.pack` after a normal session.
- Build a modded archive for inspection without launching the game or replacing the original.
- Unpack, repack, validate, and recover the game's archive with safety checks.

## Project components

- `modloader.py` is the command-line entry point. It scans mods, resolves exact-path conflicts and profiles, builds the staged archive, verifies the activated `data.pack`, launches through Steam, and restores the original after the session.
- `monitor.py` tracks the game process tree and keeps the recovery copy when the process state is uncertain.
- `hook_bridge.py` injects the DLL and validates its session-bound, per-resource status API.
- `hook/` contains the 64-bit x64 hook DLL implementing the native in-game **MODS** menu panel, dynamic resource overrides, and reverse-engineered resource/parser diagnostics.
- `pack_digp.py` and `unpack_digp.py` implement the DIGP archive tools used for packing, extraction, and validation.
- `tests/` contains the Python and C++ regression suites for archive handling, mod resolution, load order, monitoring, and the resource API.

## Requirements

- Windows.
- 64-bit Windows for the in-game mod list hook.
- Dirt Town Demo installed through Steam.
- Live resource monitoring currently supports the executable build listed in [the hook notes](hook/README.md).
- No Python installation is needed to use the release executable.

## Install the loader

1. Download and extract the ZIP from the release.
2. Copy `modloader_dt.exe` and the included `modloader/` folder into the Dirt Town Demo installation folder, beside `dirttown.exe` and `data.pack`.
3. Double-click `modloader_dt.exe`. Steam starts the game and the loader restores the original archive after the session.

Keep the `modloader/` folder beside the executable; it contains the hook DLL and the loader's logs and session files. Python is not needed to run the release executable. Close the game before starting the loader. Steam itself can stay open.

## Install a mod

1. In the game folder, create `mods` if it does not already exist.
2. Create a folder for the mod, for example `mods/BetterTruck/`.
3. Put the files you want to replace in that folder, preserving their exact paths from `data.pack`.

For example, to replace `machines/truck.toml`, place the replacement here:

```text
mods/BetterTruck/machines/truck.toml
```

The unpacked `data/` folder can be used as a reference when finding files, but the loader reads mods from `mods/`. You do not need `data/` to run mods.

There is no file-extension limit. Existing `.toml`, `.mesh`, `.png`, `.skin`, `.ttf`, `.wav`, and other resources can be replaced. The path must already exist in `data.pack`; mods cannot add new archive entries. Binary files are copied without conversion. TOML files are checked for syntax, but the loader cannot confirm that their settings make sense to the game.

To make a starter mod from a resource already in the archive, run this from the game folder:

```powershell
.\modloader_dt.exe --create-mod BetterTruck --resource machines/truck.toml
```

This creates `mods/BetterTruck/`, copies the selected resource from `data.pack`, and writes a default `mod.toml`. It will not overwrite an existing mod folder. Edit the copied file, then preview it with `--check-mods`.

### Mod priority (optional)

If two mods replace the same file, the one with the higher priority wins. Add `mod.toml` to the mod's top folder to set its priority:

```toml
[mod]
id = "better-truck"
name = "Better Truck"
version = "1.0"
author = "John Doe"
description = "Improved truck torque and suspension."
enabled = true
priority = 100
```

`id`, `name`, `version`, `author`, and `description` are optional. `id` gives a mod a stable identifier in runtime reports (defaulting to the folder name) and must be unique among installed mods; `name`, `version`, `author`, and `description` appear on the mod card in the in-game **MODS** panel and in `--check-mods`. The default priority is `0`; negative integers are allowed. If priorities are equal, the mod folder name that comes later alphabetically wins. A mod without `mod.toml` is enabled by default.

When you save changes from the in-game **MODS** panel (or create `modloader/load-order.toml`), that central file overrides the `enabled` and `priority` defaults from individual `mod.toml` manifests so updating a mod folder does not overwrite your load order. Mods in `modloader/load-order.toml` are listed from highest priority (wins conflicts) to lowest priority; newly installed mods not yet listed fall back to their `mod.toml` defaults. CLI `--enable-mod` and `--disable-mod` keep `modloader/load-order.toml` in sync when it exists.

### Profiles (optional)

Profiles select which mod folders to use. Create the `modloader/profiles/` folder, then add a TOML file such as `modloader/profiles/VanillaPlus.toml`:

```toml
[profile]
mods = ["BetterTruck", "BetterWeather"]
```

Run `modloader_dt.exe --profile VanillaPlus` to launch with that profile, or add `--profile VanillaPlus` to `--check-mods` or `--build-only`. Only the listed folders are considered; a mod with `enabled = false` remains disabled. Use `--list-profiles` to see available profiles. Without `--profile`, all enabled mod folders are used.

Create a profile from existing mod folders without writing TOML by hand:

```powershell
.\modloader_dt.exe --create-profile VanillaPlus --mods BetterTruck BetterWeather
.\modloader_dt.exe --list-profiles
```

Toggle or reorder mods, or install a mod directly from a ZIP archive, from the command line:

```powershell
.\modloader_dt.exe --disable-mod BetterTruck
.\modloader_dt.exe --enable-mod BetterTruck
.\modloader_dt.exe --set-order BetterDozer BetterTruck
.\modloader_dt.exe --install-mod .\BetterTruck.zip
```

These commands refuse to change mod files while the game is running or a recovery session is pending. `--install-mod` validates ZIP paths, checks that every resource exists in `data.pack` and parses valid TOML, and refuses to overwrite an existing mod folder.

## Check and launch mods

To build the modded archive without starting the game or replacing the original archive, run this from the game folder:

```powershell
.\modloader_dt.exe --build-only
```

To preview the selected mods without building an archive or launching the game, run:

```powershell
.\modloader_dt.exe --check-mods
```

The preview reports each mod's status and priority, effective override count, and every conflict with its winning mod. Add `--profile NAME` to preview a profile. The command records the initial archive fingerprint if none exists yet.

The result is saved as `modloader/data.modded.pack`. To play with the archive workflow, run `modloader_dt.exe`. After it confirms the game has closed, the loader restores the original archive. If it cannot confirm that, it keeps the backup for recovery. It waits up to 60 seconds for Steam to start the game; use `--startup-timeout 120` to wait longer.

### Dynamic resource overlay (no `data.pack` replacement)

To supply existing resource paths directly from enabled mod folders when the game opens them, ModLoader automatically selects **Dynamic Overlay** when the included hook DLL is present and the game executable matches the supported build (falling back safely to Archive Mode otherwise). You can also force a mode from the command line or switch modes inside the in-game **MODS** panel:

```powershell
.\modloader_dt.exe --dynamic-overlay
.\modloader_dt.exe --archive-mode
```

The loader resolves mod priority/conflicts and checks each winning source hash. For a tracked exact path, the in-game hook calls the normal archive loader, then replaces its returned byte buffer with the mod file before returning to the game. Other paths continue through `data.pack`. If a source is missing, has changed since activation, or cannot be copied into the game's buffer, the hook reports a fallback and preserves the successful archive result when available. This mode requires the included hook DLL and the supported game executable build listed in [the hook notes](hook/README.md); it fails closed for unverified builds. The loader does not write a modded archive or replace `data.pack` in this mode.

The source file is hash-checked again when requested. Editing it during a session causes the request to fall back; restart the game through ModLoader to activate the changed file. Resources already loaded or cached by the game are not refreshed, so this is load-time redirection rather than a full live reload of a running scene.

## In-game mod list

On the supported Dirt Town Demo build, ModLoader enables a native **MODS** button beside **Quit** in the main menu by default (pass `--no-native-menu` to disable it). Clicking **MODS** (or pressing **Ctrl+F10** in the main menu) opens the native **MODS** panel directly inside the game's own UI — styled like the game's Settings panel, with no separate floating Windows badge or popup window. Close the panel with its **close** button, **Esc**, **Ctrl+F10**, or by clicking **MODS** again. Each press of **MODS** records `UI_BUTTON_PRESSED` in the session log; use `--runtime-status` for the live count or `--mod-report` for the saved result.

When the included hook DLL is available, it confirms its session and PID to ModLoader before the launcher records the hook as ready. The native **MODS** panel has two tabs:

- **Load Order**: lists every installed mod folder (including disabled, out-of-profile, and invalid mods) from highest priority to lowest priority. Toggle mods **enabled/disabled** (or use **enable all** / **disable all**), reorder priority with **up/down**, expand **files (N)** to inspect active vs overridden paths, cycle profiles (`profile: ...`) and **mode: dynamic / archive**, review live conflict-winner previews, then click **save** (applies on next restart) or **apply & restart** (cleanly exits the game, updates `modloader/load-order.toml` including `active_profile` and `overlay_mode`, and automatically relaunches with automatic rollback if a relaunch fails validation). If you close the panel with unsaved edits, the main menu button shows **`mods*`** as a reminder.
- **Diagnostics**: displays every active mod selected by the current profile, per-mod aggregate counts, and every winning replaced path with live read status, latest runtime events, and parser diagnostics.

If the hook DLL is missing or the game executable has changed to an unsupported build, archive launches safely fall back without crashing and keep archive verification active.

In archive mode, ModLoader reads the activated archive again and verifies its SHA-256 and the decoded SHA-256 of every winning override. In dynamic mode, the list shows the selected mods and winning resource sources without placing them in `data.pack`; the archive hash remains the baseline. The runtime event identifies which source actually supplied each requested path.

The hook monitors the game's shared DIGP resource-open function. In archive mode, each winning resource changes to **READ_OK** when the function returns success or **READ_ERROR** when it fails. In dynamic mode, events distinguish `OVERRIDDEN` from `FALLBACK` to the pack. Repeated attempts retain success/error counts. **NOT_ACCESSED** means the hook has not seen the game request that path since injection. Events include the mod, exact resource path, source, result, byte count and details; the API reports dropped events if its bounded buffer fills. The hook is tied to the known executable hash and verifies UI function signatures before patching, so it fails closed on a different build until rechecked.

The hook also writes a session- and PID-bound status file at `modloader/resource-api.<PID>.tsv`. Query the current results from another terminal while the game is running:

```powershell
.\modloader_dt.exe --runtime-status
.\modloader_dt.exe --runtime-status --pid 14456
```

Use the in-game **All**, **Errors**, **Not used**, and **Read OK** filters to narrow the list. The mouse wheel scrolls through matching mods and resources; the error filter places affected file paths next to their owning mods. Each resource row also shows its latest matching runtime event, including its sequence, result, source, byte count, elapsed time, and any detail reported by the hook.

Export the combined report while the game is open, or read the report automatically saved after a normal session:

```powershell
.\modloader_dt.exe --mod-report
.\modloader_dt.exe --mod-report mod-report.json
```

The default JSON file is `modloader/reports/mod-report-latest.json`. It includes the archive/session state, hook state, each resource's aggregate read result and recent events. An additional path can be supplied to make a copy. `OVERRIDDEN/MOD` confirms that the hook copied mod bytes into the game's resource buffer; `READ_OK` confirms the original pack function returned a stream. The parser hook captures formatted `fatal:` messages only when they contain the exact path of a tracked mod resource; **no reported parser error is not proof that every parser accepted the file**. Neither signal alone proves gameplay effects. The hook can miss reads that happened before injection and lazy resources not requested yet. If a hook is unavailable, archive verification still works, but dynamic overlay mode refuses to launch without its required hook. Do not disable security software.

## If the loader was interrupted

Check the loader and recovery state with:

```powershell
.\modloader_dt.exe --status
```

The status command calculates a SHA-256 hash of `data.pack`, so it may take a short time on a large archive.

If the loader or computer stops unexpectedly, close the game first, then run:

```powershell
.\modloader_dt.exe --recover
```

Keep the recovery files in `modloader/` until recovery is complete. If the loader cannot confirm that every game process has closed, it keeps the backup instead of restoring it automatically. The loader refuses to replace an archive if it detects a conflict.

## Optional: unpack, repack, and validate `data.pack`

These commands are for people editing the game's archive directly. Run them from the game folder. They are not required to install or use mods.

```powershell
.\modloader_dt.exe --unpack
.\modloader_dt.exe --valid
.\modloader_dt.exe --pack
```

- `--unpack` extracts `data.pack` into `data/` and will not overwrite an existing `data/` folder.
- `--valid` checks the archive and, if present, the unpacked `data/` folder. It checks structure and TOML syntax, not whether the game accepts every setting.
- `--pack` creates a new `data.pack` from `data/`. It saves the previous archive as `data.old` and will not overwrite an existing `data.old`. Use `--pack --no-backup` to skip that backup.

The loader checks that the game is closed before changing `data.pack`. Keep a separate backup of your game files and saves before editing archives.

## Game updates

The loader records a SHA-256 fingerprint of `data.pack` when it is first launched or checked. If the archive later changes, it warns that mods may need updates but does not block the game. After confirming that the change is an intended game update, run:

```powershell
.\modloader_dt.exe --accept-game-update
```

This validates the current archive and saves its fingerprint as the new baseline. `--pack` also updates the baseline after successfully creating a new archive. The fingerprint detects changes to the archive; it does not identify a specific game version or prove mod compatibility.

## Known limitations

- Mods take effect after a game restart; there is no live reload.
- Live resource results are limited to the supported game executable and reads observed after hook injection. They confirm resource access, not parser acceptance or gameplay effect.
- The in-game list requires the included x64 hook DLL. If the executable changes, the hook fails closed until its address and compatibility are rechecked; archive verification still works.
- The DLL uses MinHook 1.3.4, included under `hook/third_party/minhook/` with its license.
- The loader starts the game through Steam and normally detects its App ID automatically. If detection fails, pass `--steam-appid <AppID>`.

## Build from source

Building requires Windows, Python 3.11 or newer, and MinGW-w64 `gcc` and `g++` in `PATH`. Run `build_exe.bat` to create `dist/v<version>/modloader_dt.exe` and `dist/v<version>/modloader/dirt_town_mod_overlay.dll`; it also copies them into the parent game installation folder.

GitHub Actions runs the Python regression suite, checks syntax, and builds the executable on pushes and pull requests to `main`. The build smoke-checks the executable's help output. A matching `vX.Y.Z` tag also validates the release ZIP contents and SHA-256 before publishing it with the matching dated changelog entry. See [RELEASING.md](RELEASING.md) for the release checklist.

## License

Original project code, documentation, and included sample assets are licensed under the [MIT License](LICENSE). Third-party components keep their own terms; the vendored MinHook license is included at `hook/third_party/minhook/LICENSE.txt`. This project license does not cover Dirt Town Demo or its game files.
