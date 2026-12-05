# Release Process

Releases are built and published via GitHub Actions when a version tag (`vX.Y.Z`) is pushed.

## Checklist

1. Ensure the working tree contains only intended changes.
2. Update the supported Steam build, screenshots, and download links in `README.md`. Move the release notes into a dated `## [X.Y.Z] - YYYY-MM-DD` section in `CHANGELOG.md` and keep the SDK guides, stubs, and examples aligned.
3. Keep version numbers synchronized across:
   - `src/loader/config.py` (`VERSION`)
   - `src/hook/state.hpp` (`MODLOADER_VERSION`)
   - `README.md`
4. Run full local verification:
   - Python tests (`PYTHONPATH=src python -m unittest discover -s tests/python -v`)
   - Build & C++ hook tests (`.\scripts\build.ps1 -Profile dev`)
   - Optional package dry-run (`.\scripts\build.ps1 -Profile release-win64 -Package`, `-Profile sdk -Package`, and `-Profile sdk-examples -Package`)
5. Commit and push to `main`, then push tag `vX.Y.Z` (only when explicitly requested).
6. Verify the GitHub Release contains `DirtTown-ModLoader-vX.Y.Z-win64.zip`, `DirtTown-ModLoader-SDK-vX.Y.Z.zip`, and `DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip` along with their `.sha256` files.

## Local Build

Run `build_exe.bat` (or `.\scripts\build.ps1 -Profile dev -InstallToGame`) to compile `dt_hook.dll`, run native C++ hook tests, build `modloader_dt.exe`, and install both into the parent Dirt Town Steam installation folder.
