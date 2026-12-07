# Release Process

DEV iterations and stable preparation are local. A stable tag (`vX.Y.Z`) pushed to GitHub starts a new CI build and publishes a GitHub Release. Obtain explicit authorization for the version and destination before publishing.

## Checklist

1. Inspect the index, working tree and current commit. Preserve unrelated edits and use a clean committed checkout for the release source. Check current Steam public and staging metadata and investigate relevant changes. The latest public build must be verified before stable publication.
2. Keep DEV changes together under `## [Unreleased]`. For a stable release, consolidate those changes into one dated `## [X.Y.Z] - YYYY-MM-DD` entry. Update compatibility information, `README.md`, the SDK guides, stubs, examples and other affected documentation.
3. Keep version numbers synchronized across:
   - `src/loader/config.py` (`VERSION`)
   - `src/hook/state.hpp` (`MODLOADER_VERSION`)
   - `README.md`
   - Run `python scripts/sync_sdk.py` to automatically sync all SDK metadata, templates, LuaLS headers, and example compatibility manifests (enforced in tests and SDK builds via `python scripts/sync_sdk.py --check`). Do not add per-version `sdk/docs/SDK_*.md` files; update `sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md` in place.
4. Commit the intended source locally before building. Use `.agents/workflow/scripts/version_build.py` to check the exact commit, review fresh Steam metadata, build and prepare the local deployment. Run `python .agents/workflow/scripts/version_build.py --help` for the current arguments. The wrapper's Steam fingerprint records reviewed metadata, it does not prove game compatibility.
5. Run the Python suite with `$env:PYTHONPATH = "src;."; python -m unittest discover -s tests/python -v` and the applicable Lua and native checks. Verify the retained stable build in the primary checkout's `dist/v<version>`, including its manifest, all three ZIPs, checksums and release notes. Install from that verified directory and wait for acceptance of required in-game tests. [Local build contract](.agents/workflow/BUILD-CONTRACT.md)
6. After explicit authorization, check the outgoing commits and tag, push the source and stable tag, then follow the GitHub Actions run. Pushing the tag automatically starts publication. CI rebuilds the artifacts, so compare the published packages with the locally tested build before treating them as validated. If hashes differ, verify and manually validate the exact CI Windows package before Nexus publication. A failed verification blocks Nexus publication.
7. Verify the GitHub Release contains `DirtTown-ModLoader-vX.Y.Z-win64.zip`, `DirtTown-ModLoader-SDK-vX.Y.Z.zip`, and `DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip` along with their `.sha256` files. Verify the tag, commit, notes and downloaded checksums. Record GitHub and Nexus outcomes independently and update the project boards with their actual status.

If a release fails partway, inspect the existing release and assets before retrying. Do not silently overwrite assets or replace a tag. A published defect is handled as a new hotfix version through the same local build, verification, acceptance and authorization steps.

## Nexus Mods

The **Publish to Nexus Mods** workflow mirrors a published stable GitHub Release to the existing DirtTown ModLoader page. It verifies all three ZIPs against their release checksums before uploading. The Windows ZIP goes in Main Files. The two SDK ZIPs go in Optional Files. [Nexus Mods page](https://www.nexusmods.com/dirttown/mods/9)

1. In GitHub's Actions settings, store your Nexus Mods API key as the `NEXUSMODS_API_KEY` secret. [Nexus Mods API Access](https://www.nexusmods.com/users/myaccount?tab=api) Â· [GitHub Actions secrets](https://docs.github.com/en/actions/how-tos/write-workflows/choose-what-workflows-do/use-secrets?tool=webui)
2. Set `NEXUS_MODLOADER_FILE_ID`, `NEXUS_SDK_FILE_ID`, and `NEXUS_SDK_EXAMPLES_FILE_ID` as Actions variables for the three persistent file IDs. A dry run with the key lists the file names and IDs. You can also find them under **Files â†’ Advanced** or **Manage Files**. If a package has no file yet, add its first version in Nexus before configuring it. [Official upload action](https://github.com/Nexus-Mods/upload-action#how-to-find-the-file-id--mod-id)
3. Use **Actions â†’ Publish to Nexus Mods â†’ Run workflow** and enter the GitHub Release tag. Leave **Upload to Nexus Mods after verifying the release** off for a package check without Nexus credentials. Turn it on when publishing has been requested. The optional changelog field accepts player-facing release notes.
4. Verify the version and scan status for each package under **Files**. The workflow skips versions already present in their file group and leaves any existing changelog entry in place, so you can rerun it after a partial upload. Nexus handles file review through its normal upload process. An upload or a visible listing is not a successful public distribution while a required file is quarantined. Record the block and follow the platform review process. [Nexus scan statuses](https://help.nexusmods.com/article/117-file-scan-statuses)

Supply `summary` or the full BBCode `description` only when updating the mod page copy. The workflow sends the supplied fields to the experimental v3 `Edit mod details` endpoint. The summary limit is 350 characters. Each file description has a separate 255-character limit. [Nexus Mods API schema](https://github.com/Nexus-Mods/Vortex/blob/master/packages/nexus-api-v3/schema/openapi.yaml) Â· [Upload action inputs](https://github.com/Nexus-Mods/upload-action#inputs)

## Local Build

Use the version build wrapper after committing the intended source. It checks Steam metadata before building and supports a build-only mode for audit use. Local deployment must verify the selected game directory and artifact hashes, stop if the game is running, preserve user data and keep a rollback receipt. Consult the wrapper's `--help` and `.agents/workflow/BUILD-CONTRACT.md` for current commands and limitations.

Steam metadata uses anonymous SteamCMD. Authorized staging downloads use the isolated local SteamCMD installation described in [the build contract](.agents/workflow/BUILD-CONTRACT.md#isolated-steam-staging-download). The client directory, its local state and downloaded depot files stay outside Git and release archives.
