# Changelog

Notable changes and fixes for each version are listed here. Changes under **Unreleased** will be moved into a version entry when the next release is published.

## [Unreleased]

## [0.8.0] - 2026-11-30

### Added

- Added `--check-mods` to preview active mods, effective overrides, conflicts, and winners without building an archive.
- Added `--status` to report game-process, archive-fingerprint, session, and recovery status.
- Added `--runtime-status` to query the live, per-resource API while the game is running.
- Added hash-based `data.pack` change warnings and `--accept-game-update` to accept a validated archive as the new baseline.
- Added named mod profiles selected with `--profile` and listed with `--list-profiles`.
- Added `--create-mod` to scaffold a mod by copying a selected resource from `data.pack` and writing a default manifest.
- Added post-activation verification of the active `data.pack` hash and decoded hash of every winning override before Steam starts.
- Added an in-process hook on the game's shared DIGP resource-open function, with per-file `NOT_ACCESSED`, `READ_OK`, `READ_ERROR`, and mixed-attempt states.
- Added in-game tracking for every enabled mod selected by the current profile, including BetterDozer, BetterTruck, and mods with no winning replacements.
- Added a session-, PID-, archive-, and executable-bound `resource-api.<PID>.tsv` status API and per-mod aggregate outcomes.
- Added **Ctrl+F10** as a shortcut for opening and closing the in-game mod list.
- Added optional stable `id` values in `mod.toml`, session IDs, exact decoded-resource SHA-256 hashes, and PID-bound hook-ready acknowledgements.
- Added vendored MinHook 1.3.4 sources and license for the x64 resource hook.
- Corrected process-handle access rights used to read a game's exit code.

### Documentation

- Documented mod previews, status and recovery, archive change warnings, profiles, and starter mod creation.
- Reorganized the README around the description, features, requirements, installation, mod setup, recovery, and archive tools.
- Documented archive verification, live resource API results, executable compatibility checks, and the limits of read-level evidence.
- Added a release checklist and documented GitHub Actions builds and tag-based releases.

### Build and release

- Added a shared Windows build script for the executable and hook DLL.
- Added GitHub Actions syntax checks and automatic ZIP, checksum, and GitHub Release publishing from matching version tags.

### Notes

- The in-game overlay and live resource API require the included 64-bit hook DLL. If injection is unavailable, ModLoader still starts the game with the verified archive.
- The mod list is a native Windows overlay above the game window, not a control inserted into the game's own menus.
- The resource hook is enabled only for the known executable SHA-256 and fails closed on other builds.
- `READ_OK` confirms the game returned the resource stream; parser-level errors after that call and gameplay effects are outside this API's current coverage.
- The DLL attaches after process creation, so reads before injection and lazy reads not yet requested can remain `NOT_ACCESSED`.

## [0.7.2] - 2026-11-29

### Changed

- Documented that mods can replace any existing `data.pack` resource, including binary files, by keeping the exact archive path.
- Clarified that replacement bytes are copied as-is, the original compression mode is preserved, and mods cannot add archive entries.
- Updated the source version and build instructions to `0.7.2`.

### Notes

- Documentation and versioning release; runtime behavior did not change.

## [0.7.1]

### Fixed

- Kept the original archive and recovery state when a Steam launch request had begun but the loader could not safely confirm startup or shutdown.
- Created missing output directories while packing.

### Changed

- Increased the default Steam startup wait to 60 seconds.
- Waited briefly for game child processes to become visible after a launcher exits.

## [0.7.0]

### Fixed

- Refused to pack while the game was running or its state could not be confirmed, with another check immediately before replacing `data.pack`.
- Kept the modded archive in place when the monitor could not confirm that tracked game processes had exited.
- Required `enabled` in a mod manifest to be a TOML Boolean and checked TOML extensions without regard to letter case.

### Changed

- Packed directly from `data/`, avoiding a temporary ZIP and excluding `data/data.pack` from the input.
- Streamed archive validation and extraction to reduce memory use.
