# Local version builds

Use Python 3.11+ and the repository's `scripts/build.ps1`. Commit the intended source, version constants, and docs first. Use a clean committed checkout with no ignored overrides under the build inputs. Leave DEV notes in Unreleased. A stable version needs a single dated changelog entry. [Release procedure](../../RELEASING.md)

1. Run `python .agents/workflow/scripts/version_build.py --expected-commit <HEAD> --steamcmd <path> --check-only`. Review the public and staging observations, including changed depot manifests. Use `--input <recent ignored anonymous capture>` if running the metadata query separately. A fingerprint identifies an observation. Compatibility requires its own evidence.
2. Run the same command with `--reviewed-steam-fingerprint <fingerprint>` in place of `--check-only`. Use `--build-only` for artifact verification on its own. For normal local development specify `--game-root <reviewed path> --branch public --game-sha256 <hash> --archive-sha256 <hash>` to install after verification. Use an ignored unused `--output-root` to preserve an earlier build.
3. The wrapper runs both Python suites. DEV and Stable use optimized production compiler flags and normal PyInstaller entry points. Both run the isolated C++ tests, which exercise the Lua runtime, and check launcher help. DEV produces binaries and the build manifest. Stable also builds the Windows ZIP, SDK ZIP and SDK Examples ZIP with checksums and release notes.
4. Public deployment checks Steam AppState, branch, Build ID, Windows depot manifests, executable/archive hashes and the existing production compatibility probe. For staging use the isolated acquisition below and pass its ignored JSON receipt with `--staging-receipt`.
5. The installer uses the launcher lock, checks game, launcher and updater processes, and fails on pending updates or archive recovery. Keep the game and launcher closed until it finishes. It verifies and backs up only the two managed binaries. The receipt is printed and stored under ignored local state. Run `python .agents/workflow/scripts/local_deployment.py --rollback <receipt>` to restore them. Rollback checks the game identity, current binary hashes and backup hashes. Preserve the receipt after a partial failure. If Steam changes the target build before rollback, inspect and recover the installation separately.
6. For manual checks, reuse an ordinary SDK example. `python .agents/workflow/scripts/test_mods.py prepare <example> --installation <receipt>` packages and installs a temporary ZIP. Use an example absent from the active profile to avoid duplicate mod IDs. After testing, `python .agents/workflow/scripts/test_mods.py cleanup <cleanup-receipt>` removes only the owned unchanged copy. See the [Polish test template](MANUAL-TEST-TEMPLATE.md).

The builder's legacy `-InstallToGame` is blocked. The local wrapper never starts the game or publishes. CI calls the raw builder on a checked-out commit and follows the release procedure.

## Isolated Steam staging download

Sign in manually to the isolated SteamCMD client in `.codex/cache/steamcmd` and exit it after saving the login. Then run from the primary checkout:

```powershell
python .agents/workflow/scripts/steam_staging.py --account <authorized-account-name>
```

The workflow refreshes metadata with `login anonymous`. A separate process uses SteamCMD's remembered login for the manifest-pinned download. The account name is the only login argument. SteamCMD owns its login files. The workflow suppresses the raw console output and publishes neither the client cache nor download records.

The download lives under the client's isolated `steamapps/content` directory. On success the command reports the exact manifest confirmed by SteamCMD, a compatibility probe and an ignored receipt under `.codex/state`. The probe is static. A later download can overwrite that depot directory. The staging build gate checks receipt and file hashes again before deployment.
