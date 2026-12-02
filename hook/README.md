# In-game resource API

The x64 DLL in this folder provides the native in-game **MODS** menu panel, dynamic resource overrides, and resource/parser diagnostics from inside Dirt Town. `build_exe.bat` builds it with the vendored MinHook 1.3.4 sources under `third_party/minhook/`.

## What it reports

In archive mode, before Steam starts the game, ModLoader verifies the activated `data.pack` hash and the decoded SHA-256 hash of every winning mod override. A resource present with the expected hash is recorded as an active archive override. In dynamic mode it verifies the baseline archive and hashes the winning source files under `mods/`; the active source is the mod file rather than an entry added to the archive.

The DLL adds a live resource signal and, in dynamic mode, can override an exact manifest-listed path. Reverse engineering identified the game's shared DIGP resource-open function at RVA `0x00D1B030`. The hook is installed only when the game executable SHA-256 matches the supported build:

```text
D8FDDD701778B9C4E19FFEEDC68243D49BAC983C87E6900CC6D14F6997C0E898
```

In archive mode, the hook records the path and actual return value. In dynamic mode, it calls the original archive function first, then replaces the returned resource byte buffer for a matching path with the verified file from `mods/`. The known build returns a 32-byte `GameByteString`; the hook uses the game's allocator and supports its inline and heap buffer forms. It validates the source path stays under the game `mods/` directory, checks the expected SHA-256, and caps resource size. The archive function remains the fallback when the override source or buffer replacement fails and the archive read succeeded.

Start that mode from the game folder with `modloader_dt.exe --dynamic-overlay`. It does not copy or replace `data.pack`. Resource bytes are selected when the game requests a path; already loaded/cached objects are not refreshed, and editing a source file while the game runs causes a hash-mismatch fallback. Restart the game through ModLoader to activate changed files. The hook refuses to run on an executable whose hash is not listed above.

The API distinguishes:

- `NOT_ACCESSED`: this hook has not seen the game request the override.
- `READ_OK`: the game's resource-open/read function returned success.
- `READ_ERROR`: that function returned failure.
- `READ_OK_WITH_ERRORS`: different attempts for the same path had both results.

The native **MODS** panel shows every profile-selected active mod, including BetterDozer and BetterTruck and mods with zero winning overrides. It lists every winning resource and its live read/event status directly from in-memory hook state without reading back the TSV file; archive mode verifies hashes in the active pack, while dynamic mode identifies the mod file as the active source. Click **MODS** beside **Quit** (or press **Ctrl+F10** in the main menu) to open it.

The panel can filter all resources, resource errors, files not accessed yet, or successful reads, and scrolls natively inside the game's Dear ImGui UI. Each resource row shows its latest matching runtime event: sequence, type, result/source, byte count, elapsed time, and the event detail when one was recorded.

## Parser diagnostics

For the supported executable build, a second hook observes formatted `fatal:` messages from the game's Universal C Runtime. If a message contains the exact path of a tracked mod resource, the API records the message and links it to that resource and mod. The overlay error filter includes these files, and `--mod-report` exports the diagnostic text.

This is a narrow signal: it does not capture every possible parser or asset error. Messages that do not contain an exact tracked resource path are not attributed, and no captured message does not prove the game accepted or used the resource correctly. `READ_OK` continues to mean only that the resource-open function returned a stream.

## Local status API

By default on launch (disable with `--no-native-menu`), the V5 session manifest requests the built-in `MOD_LIST` action. On the supported build with matching UI signatures, the main menu's **MODS** button renders the tracking panel natively inside the game's UI (no separate Win32 overlay window or floating badge). The status file uses V4 and adds one tab-separated row with `NATIVE_MENU`, `modloader.mod_list`, availability and a per-process press count. Availability is `ACTIVE`, `UNAVAILABLE` or `UNSUPPORTED_BUILD`. Logs record each press with session, PID and sequence. The JSON report exposes the same count in `session.processes[].native_menu.presses`.

The default launch writes `modloader/resource-api.<PID>.tsv` using format V3. Both modes publish atomically. The file is bound to the random session ID, game PID, archive hash, executable hash, mod IDs, resource paths, and resource hashes. It also reports overlay mode, total hook calls, calls matched to modded resources, parser-hook state, path-attributed `fatal:` diagnostics, a bounded recent event list, and the number of events dropped when full. The Python reader also accepts V1 and V2 status files.

While the game is running, query it from another terminal:

```powershell
.\modloader_dt.exe --runtime-status
.\modloader_dt.exe --runtime-status --pid 1234
```

Python integrations can use `hook_bridge.read_resource_api_status(path, session_id=..., pid=..., expected_archive_hash=..., expected_mods=..., expected_resources=...)`. The reader validates the schema and checks that returned resource and parser-error rows match the active mod manifest.

The resource API records events such as `OVERRIDDEN/MOD`, `FALLBACK/PACK_FALLBACK`, `READ_OK/PACK`, `READ_ERROR/NONE`, and `PARSER_ERROR`. The reader checks session, process, mode, and event/resource identity before ModLoader displays or exports these events. This is a diagnostics pipeline only; it does not execute arbitrary mod commands or prove that a setting changed gameplay.

## Limits

`READ_OK` confirms that the game's archive function resolved and returned its resource stream. `OVERRIDDEN/MOD` confirms that the hook installed mod bytes into the returned game buffer. The parser hook may associate some later errors with a modded file, but it is not a complete parser or asset-validation interface; neither event proves gameplay effects.

The hook attaches after Steam creates `dirttown.exe`, so resources read before injection may remain `NOT_ACCESSED`. Lazy resources can also be requested later in a session. That state means “not seen by this hook,” not that ModLoader failed to activate an override. Dynamic replacement happens only when the resource-open function is called; it does not refresh objects already loaded or held in a game cache.

The current hook is specific to the executable hash above. If the game is updated, the overlay reports an unsupported build and does not patch an unknown function address. ModLoader still verifies the archive and can start the game, but live resource results require a new reverse-engineered address and compatibility check.

The panel is rendered inside the game's own main menu UI on the verified build and fails closed if any expected executable hash or UI function signature mismatches. The injector uses `CreateRemoteThread` and `LoadLibraryW` (and confirms the 64-bit module handle via `EnumProcessModules`); if injection is blocked, archive mode still starts with the verified archive while the live resource API is unavailable. Do not disable security software.
