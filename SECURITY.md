# Security Policy

## Supported Versions

| Version | Supported |
| :--- | :--- |
| `0.8.x` (latest) | Yes |
| `< 0.8.0` | No |

Only the latest `0.8.x` release receives security fixes.

## Reporting a Vulnerability

If you discover a security vulnerability in **DirtTown ModLoader** — such as:

- escaping the embedded **Lua 5.4** sandbox (`dt_hook.dll`),
- path traversal / Zip Slip / symlink bypass when loading mod folders or `.zip` mod archives,
- TOCTOU hash-verification bypasses in Dynamic Overlay or script loading,
- memory corruption or unsafe handling in `dt_hook.dll` IPC / manifest parsing, or
- unintended PII leakage in optional crash reporting / telemetry,

please **do not** open a public GitHub issue.

Instead, report it privately using **GitHub Private Vulnerability Reporting**:

1. Open the **Security** tab of the repository on GitHub.
2. Click **Advisories** → **Report a vulnerability**.
3. Include a clear description, affected version, reproduction steps or minimal PoC, and potential impact.

We aim to acknowledge reports within **72 hours** and coordinate a fix before public disclosure.

## Security Model & Scope

DirtTown ModLoader is designed around defense-in-depth for community mods:

- **Lua 5.4 Sandbox:** Mod scripts run without `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`, or binary bytecode loading, under strict memory (8 MiB), instruction (2M load / 250k per-frame & per-tick), and storage (`modloader/mod-data/<mod_id>.json`, 64 KiB cap) limits.
- **Path Containment & Integrity:** Dynamic overrides and scripts (from `mods/` or staged `.runtime/zip-mods/`) are verified via `GetFinalPathNameByHandleW` containment checks and SHA-256 verification before use.
- **Archive & ZIP Safety:** `.zip` mods reject path traversal (`..`, absolute paths, drive letters), Unix symlinks, excessive entry counts, and zip bombs (>512 MiB uncompressed).
- **Opt-In Telemetry:** Crash reporting and anonymous technical telemetry are strictly opt-in (prompted on first launch), strip machine names and OS usernames from file paths, and can be disabled at any time via `modloader/config.toml`, `--no-telemetry`, or `DT_NO_TELEMETRY=1`.
- **Out of Scope:** Official game bugs in `dirttown.exe`, third-party mod gameplay balance, or future explicitly opt-in native `.dll` plugins (`v0.9.x`, which by definition execute native code outside the Lua sandbox when explicitly authorized by the player).
