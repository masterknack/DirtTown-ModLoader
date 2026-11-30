# In-game resource API

The x64 DLL in this folder provides the in-game mod list overlay and observes resource reads from inside Dirt Town. `build_exe.bat` builds it with the vendored MinHook 1.3.4 sources under `third_party/minhook/`.

## What it reports

Before Steam starts the game, ModLoader verifies the activated `data.pack` hash and the decoded SHA-256 hash of every winning mod override. A resource present with the expected hash is recorded as an active override. This is ModLoader's archive verification.

The DLL adds a second, live signal. Reverse engineering identified the game's shared DIGP resource-open function at RVA `0x00D1B030`. The hook records the path passed to that function and its actual return value. It is installed only when the game executable SHA-256 matches the supported build:

```text
D8FDDD701778B9C4E19FFEEDC68243D49BAC983C87E6900CC6D14F6997C0E898
```

The API distinguishes:

- `NOT_ACCESSED`: this hook has not seen the game request the override.
- `READ_OK`: the game's resource-open/read function returned success.
- `READ_ERROR`: that function returned failure.
- `READ_OK_WITH_ERRORS`: different attempts for the same path had both results.

The overlay shows every profile-selected active mod, including BetterDozer and BetterTruck and mods with zero winning overrides. It lists every winning resource and its archive-verified hash. Click **MOD LIST** or press **Ctrl+F10** to open it.

## Local status API

The DLL atomically writes `modloader/resource-api.<PID>.tsv`. The file is bound to the random session ID, game PID, archive hash, executable hash, mod IDs, resource paths, and resource hashes. It also reports total hook calls and calls matched to modded resources.

While the game is running, query it from another terminal:

```powershell
.\modloader_dt.exe --runtime-status
.\modloader_dt.exe --runtime-status --pid 1234
```

Python integrations can use `hook_bridge.read_resource_api_status(path, session_id=..., pid=..., expected_archive_hash=..., expected_mods=..., expected_resources=...)`. The reader validates the schema and checks that the returned rows match the active mod manifest.

The API reports the resource function's result only. It does not observe later TOML, mesh, image, font, or audio parsing, or prove that a setting changed gameplay.

## Limits

`READ_OK` confirms that the game's resource function resolved and returned the resource stream. Parser-level errors after that call are outside this API's current coverage.

The hook attaches after Steam creates `dirttown.exe`, so resources read before injection may remain `NOT_ACCESSED`. Lazy resources can also be requested later in a session. That state means “not seen by this hook,” not that ModLoader failed to place the verified file in `data.pack`.

The current hook is specific to the executable hash above. If the game is updated, the overlay reports an unsupported build and does not patch an unknown function address. ModLoader still verifies the archive and can start the game, but live resource results require a new reverse-engineered address and compatibility check.

The overlay is a Windows window above the game, not a control inserted into the game's own menus. The injector uses `CreateRemoteThread` and `LoadLibraryW`; if injection is blocked, the archive remains verified but the live resource API is unavailable. Do not disable security software.
