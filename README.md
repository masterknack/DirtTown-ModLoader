# DirtTown ModLoader

## Description

DirtTown ModLoader lets you install resource-replacement mods for **Dirt Town Demo**. It applies files from your `mods/` folders to the game's `data.pack`, starts the game through Steam, and restores the original archive after the game closes. The current release is **0.8.0**.

[Download the latest release](https://github.com/masterknack/DirtTown-ModLoader/releases/latest)

See the [changelog](CHANGELOG.md) for changes and fixes by version.

## Features

- Preview enabled mods, effective overrides, conflicts, and the winning mod before launching.
- Create a starter mod by copying any selected resource from `data.pack` into a new mod folder.
- Use named profiles to select a set of mods without editing each mod's manifest.
- See game, archive, last-session, and recovery status from the command line.
- Verify the activated archive and every winning mod resource before asking Steam to start the game.
- Track live resource reads and failures through the game's internal resource API; query them with `--runtime-status`.
- Warn when `data.pack` differs from the last accepted fingerprint, which may indicate a game update.
- Replace existing text and binary resources, including TOML, mesh, image, font, and sound files.
- Resolve conflicts between mods with configurable priorities.
- Show an in-game `MOD LIST` badge with the active mod count and a clickable list of winning mods.
- Launch the game through Steam and restore the original `data.pack` after a normal session.
- Build a modded archive for inspection without launching the game or replacing the original.
- Unpack, repack, validate, and recover the game's archive with safety checks.

## Project components

- `modloader.py` is the command-line entry point. It scans mods, resolves exact-path conflicts and profiles, builds the staged archive, verifies the activated `data.pack`, launches through Steam, and restores the original after the session.
- `monitor.py` tracks the game process tree and keeps the recovery copy when the process state is uncertain.
- `hook_bridge.py` injects the DLL and validates its session-bound, per-resource status API.
- `hook/` contains the 64-bit Windows overlay and the reverse-engineered resource hook. It lists selected mods and records actual resource-function results.
- `pack_digp.py` and `unpack_digp.py` implement the DIGP archive tools used for packing, extraction, and validation.
- `tools/` contains optional Blender and command-line utilities for supported static DIGM v2 meshes. See [`tools/README.md`](tools/README.md) for installation and format limits.
- `tests/` contains the Python regression suite for archive handling, mod resolution, monitoring, and the resource API.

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
enabled = true
priority = 100
```

`id` is optional and gives a mod a stable identifier in runtime reports. If omitted, the folder name is used. IDs must be unique among installed mods. The default priority is `0`; negative integers are allowed. If priorities are equal, the mod folder name that comes later alphabetically wins. A mod without `mod.toml` is enabled by default.

### Profiles (optional)

Profiles select which mod folders to use. Create the `modloader/profiles/` folder, then add a TOML file such as `modloader/profiles/VanillaPlus.toml`:

```toml
[profile]
mods = ["BetterTruck", "BetterWeather"]
```

Run `modloader_dt.exe --profile VanillaPlus` to launch with that profile, or add `--profile VanillaPlus` to `--check-mods` or `--build-only`. Only the listed folders are considered; a mod with `enabled = false` remains disabled. Use `--list-profiles` to see available profiles. Without `--profile`, all enabled mod folders are used.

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

The result is saved as `modloader/data.modded.pack`. To play, run `modloader_dt.exe`. After it confirms the game has closed, the loader restores the original archive. If it cannot confirm that, it keeps the backup for recovery. It waits up to 60 seconds for Steam to start the game; use `--startup-timeout 120` to wait longer.

## In-game mod list

When the included hook DLL is available, a small Windows overlay appears in the top-right of the game window. The DLL confirms its session and PID to ModLoader before the launcher records the hook as ready. Its badge counts every enabled mod selected by the current profile, including mods with no winning replacements. Click **MOD LIST** to open tracking, or press **Ctrl+F10**. The panel gives each mod its own aggregate status and lists every winning replaced path beneath it, so mods such as BetterDozer and BetterTruck are tracked independently.

After replacing `data.pack`, ModLoader reads the activated archive again and verifies its SHA-256 and the decoded SHA-256 of every winning override. The in-game list shows every selected mod and every winning resource, including BetterDozer and BetterTruck. **Loaded in active data.pack** means the resource is present there with the expected bytes. This archive check is separate from the runtime result: the resource API reports whether the game later requested and read that path successfully.

The hook also observes the game's shared DIGP resource-open function. For the supported executable build, each winning resource changes to **READ_OK** when that function returns success or **READ_ERROR** when it fails. Repeated attempts retain both success and failure counts. **NOT_ACCESSED** means the hook has not seen the game request that path since injection; it does not undo the archive verification. The hook is tied to the known game executable hash, so it refuses to patch a different build until its function address is checked.

The mod list is a Windows overlay above the game window, not a control inserted into the game's own menus. It writes a session- and PID-bound file at `modloader/resource-api.<PID>.tsv`. Query the current results from another terminal while the game is running:

```powershell
.\modloader_dt.exe --runtime-status
.\modloader_dt.exe --runtime-status --pid 14456
```

Python integrations can use `hook_bridge.read_resource_api_status(...)` to read and validate the same API. `READ_OK` confirms that the game's resource function returned the stream; parser-level errors after that call and gameplay effects are outside this API's current coverage. The hook can miss resources read before DLL injection and lazy resources not requested yet. If the DLL is missing or injection is blocked, the archive remains verified but live resource results are unavailable. Do not disable security software.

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

GitHub Actions checks Python syntax on pushes and pull requests to `main`. Pushing a matching `vX.Y.Z` tag builds a release ZIP containing the executable, hook DLL, license, README, changelog, and a `src/` snapshot of the tagged source. It publishes the ZIP and its SHA-256 checksum as a GitHub Release, using the matching dated changelog entry for release notes. See [RELEASING.md](RELEASING.md) for the release checklist.
