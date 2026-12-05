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

## Nexus Mods

The **Publish to Nexus Mods** workflow mirrors a published stable GitHub Release to the existing DirtTown ModLoader page. It verifies all three ZIPs against their release checksums before uploading. The Windows ZIP goes in Main Files. The two SDK ZIPs go in Optional Files. [Nexus Mods page](https://www.nexusmods.com/dirttown/mods/9)

1. In GitHub's Actions settings, store your Nexus Mods API key as the `NEXUSMODS_API_KEY` secret. [Nexus Mods API Access](https://www.nexusmods.com/users/myaccount?tab=api) · [GitHub Actions secrets](https://docs.github.com/en/actions/how-tos/write-workflows/choose-what-workflows-do/use-secrets?tool=webui)
2. Set `NEXUS_MODLOADER_FILE_ID`, `NEXUS_SDK_FILE_ID`, and `NEXUS_SDK_EXAMPLES_FILE_ID` as Actions variables for the three persistent file IDs. A dry run with the key lists the file names and IDs. You can also find them under **Files → Advanced** or **Manage Files**. If a package has no file yet, add its first version in Nexus before configuring it. [Official upload action](https://github.com/Nexus-Mods/upload-action#how-to-find-the-file-id--mod-id)
3. Use **Actions → Publish to Nexus Mods → Run workflow** and enter the GitHub Release tag. Leave **Upload to Nexus Mods after verifying the release** off for a package check without Nexus credentials. Turn it on when publishing has been requested. The optional changelog field accepts player-facing release notes.
4. Verify the version and scan status for each package under **Files**. The workflow skips versions already present in their file group and leaves any existing changelog entry in place, so you can rerun it after a partial upload. Nexus handles file review through its normal upload process. [Nexus scan statuses](https://help.nexusmods.com/article/117-file-scan-statuses)

Supply `summary` or the full BBCode `description` only when updating the mod page copy. The workflow sends the supplied fields to the experimental v3 `Edit mod details` endpoint. The summary limit is 350 characters. Each file description has a separate 255-character limit. [Nexus Mods API schema](https://github.com/Nexus-Mods/Vortex/blob/master/packages/nexus-api-v3/schema/openapi.yaml) · [Upload action inputs](https://github.com/Nexus-Mods/upload-action#inputs)

## Local Build

Run `build_exe.bat` (or `.\scripts\build.ps1 -Profile dev -InstallToGame`) to compile `dt_hook.dll`, run native C++ hook tests, build `modloader_dt.exe`, and install both into the parent Dirt Town Steam installation folder.
