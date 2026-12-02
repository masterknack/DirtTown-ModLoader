# Release process

The project uses a version tag (`vX.Y.Z`) to build and publish a GitHub Release. GitHub Actions runs the regression suite and Python syntax checks, builds the Windows executable and hook DLL, smoke-checks the executable, validates the release ZIP and its SHA-256 checksum, then publishes it. The ZIP includes the project `LICENSE` and the separate MinHook license. Release notes come from the matching dated entry in `CHANGELOG.md`.

## When preparing a release

1. Review the actual project state and keep unrelated working-tree changes out of the release.
2. Update `README.md` and `CHANGELOG.md` to match the shipped behavior. Move the finished changes from **Unreleased** into `## [X.Y.Z] - YYYY-MM-DD`.
3. Set the same `X.Y.Z` in `modloader.py` (`VERSION`), `hook_bridge.py` (`HOOK_VERSION`), `hook/dirt_town_mod_overlay.cpp` (fallback `MODLOADER_VERSION`), and `README.md`. `scripts/build-release.ps1` also passes `MODLOADER_VERSION_RAW` directly when compiling the DLL.
4. Build and review the ZIP locally if needed. The release workflow rejects a tag if its version differs from the source or if the changelog entry is still **Unreleased**.
5. Commit and push the reviewed release changes to `main`, then push the matching `vX.Y.Z` tag.
6. Check the Actions run and verify that the GitHub Release contains the ZIP and its `.sha256` file.

The workflow does not commit or push source changes. Those steps are performed only when the user explicitly asks to prepare and publish a release. Do not include local game files, logs, mods, or `data.pack` in the release archive.

## Local build

Run `build_exe.bat` to build the EXE and hook DLL, then copy them into the parent Dirt Town Demo installation folder. Building requires Python, PyInstaller from `requirements-build.txt`, and MinGW-w64 `gcc` and `g++` in `PATH`.
