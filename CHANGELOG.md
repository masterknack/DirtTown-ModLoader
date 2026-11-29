# Changelog

Notable changes and fixes for each version are listed here. Changes under **Unreleased** will be moved into a version entry when the next release is published.

## Unreleased

### Documentation

- Reorganized the README around the description, features, requirements, installation, mod setup, recovery, and archive tools.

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
