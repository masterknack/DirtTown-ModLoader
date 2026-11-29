# DirtTown ModLoader

## Description

DirtTown ModLoader lets you install resource-replacement mods for **Dirt Town Demo**. It applies files from your `mods/` folders to the game's `data.pack`, starts the game through Steam, and restores the original archive after the game closes. Current version: **0.7.2**.

[Download the latest release](https://github.com/masterknack/DirtTown-ModLoader/releases/latest)

See the [changelog](CHANGELOG.md) for changes and fixes by version.

## Features

- Replace existing text and binary resources, including TOML, mesh, image, font, and sound files.
- Resolve conflicts between mods with configurable priorities.
- Launch the game through Steam and restore the original `data.pack` after a normal session.
- Build a modded archive for inspection without launching the game or replacing the original.
- Unpack, repack, validate, and recover the game's archive with safety checks.

## Requirements

- Windows.
- Dirt Town Demo installed through Steam.
- No Python installation is needed to use the release executable.

## Install the loader

1. Download and extract the ZIP from the latest release.
2. Copy `modloader_dt.exe` into the Dirt Town Demo installation folder, beside `dirttown.exe` and `data.pack`.
3. Double-click `modloader_dt.exe`. Steam starts the game.

Python is not needed to run the release executable. Close the game before starting the loader. Steam itself can stay open.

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

### Mod priority (optional)

If two mods replace the same file, the one with the higher priority wins. Add `mod.toml` to the mod's top folder to set its priority:

```toml
[mod]
enabled = true
priority = 100
```

The default priority is `0`; negative integers are allowed. If priorities are equal, the mod folder name that comes later alphabetically wins. A mod without `mod.toml` is enabled by default.

## Check and launch mods

To build the modded archive without starting the game or replacing the original archive, run this from the game folder:

```powershell
.\modloader_dt.exe --build-only
```

The result is saved as `modloader/data.modded.pack`. To play, run `modloader_dt.exe`. After it confirms the game has closed, the loader restores the original archive. If it cannot confirm that, it keeps the backup for recovery. It waits up to 60 seconds for Steam to start the game; use `--startup-timeout 120` to wait longer.

## If the loader was interrupted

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

## Known limitations

- Mods take effect after a game restart; there is no live reload.
- The loader cannot confirm that the game engine actually used a replaced resource.
- The loader starts the game through Steam and normally detects its App ID automatically. If detection fails, pass `--steam-appid <AppID>`.

## Build from source

Building requires Windows and Python 3.11 or newer. Run `build_exe.bat`; it creates `dist/v0.7.2/modloader_dt.exe`. The script also copies the executable to the parent folder. The release ZIP contains the source files under `src/`.
