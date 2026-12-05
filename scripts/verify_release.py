"""Validate the contents and SHA-256 checksum of a ModLoader release or SDK ZIP."""

from __future__ import annotations

import argparse
import hashlib
import hmac
import re
import sys
import zipfile
from pathlib import Path


REQUIRED_ENTRIES_BY_PROFILE = {
    "release-win64": {
        "modloader_dt.exe",
        "modloader/dt_hook.dll",
        "LICENSE",
        "MINHOOK-LICENSE.txt",
        "LUA-LICENSE.txt",
        "README.md",
        "CHANGELOG.md",
    },
    "sdk": {
        "LICENSE",
        "README.md",
        "sdk/README.md",
        "sdk/DESIGN.md",
        "sdk/docs/RESOURCE_MODS.md",
        "sdk/docs/LUA_SCRIPTING.md",
        "sdk/docs/IN_GAME_UI.md",
        "sdk/docs/TICK_AND_INPUT.md",
        "sdk/docs/WORLD_MAP_HUD.md",
        "sdk/docs/VEHICLES_AND_FEATURES.md",
        "sdk/lua/dt.lua",
        "sdk/templates/mod.toml",
        "sdk/templates/init.lua",
    },
    "sdk-examples": {
        "LICENSE",
        "README.md",
        "sdk/README.md",
        "sdk/DESIGN.md",
        "sdk/docs/RESOURCE_MODS.md",
        "sdk/docs/LUA_SCRIPTING.md",
        "sdk/docs/IN_GAME_UI.md",
        "sdk/docs/TICK_AND_INPUT.md",
        "sdk/docs/WORLD_MAP_HUD.md",
        "sdk/docs/VEHICLES_AND_FEATURES.md",
        "sdk/lua/dt.lua",
        "sdk/templates/mod.toml",
        "sdk/templates/init.lua",
        "sdk/examples/basic_override/mod.toml",
        "sdk/examples/basic_override/README.md",
        "sdk/examples/lua_patch/mod.toml",
        "sdk/examples/lua_patch/scripts/init.lua",
        "sdk/examples/lua_patch/README.md",
        "sdk/examples/lua_ui_panel/mod.toml",
        "sdk/examples/lua_ui_panel/scripts/init.lua",
        "sdk/examples/lua_ui_panel/README.md",
        "sdk/examples/lua_tick_input/mod.toml",
        "sdk/examples/lua_tick_input/scripts/init.lua",
        "sdk/examples/lua_tick_input/README.md",
        "sdk/examples/lua_world_map_hud/mod.toml",
        "sdk/examples/lua_world_map_hud/scripts/init.lua",
        "sdk/examples/lua_world_map_hud/README.md",
        "sdk/examples/lua_realistic_vehicle_hud/mod.toml",
        "sdk/examples/lua_realistic_vehicle_hud/scripts/init.lua",
        "sdk/examples/lua_realistic_vehicle_hud/README.md",
        "sdk/examples/lua_drive_range/mod.toml",
        "sdk/examples/lua_drive_range/scripts/init.lua",
        "sdk/examples/lua_drive_range/README.md",
        "sdk/examples/lua_vehicle_lifecycle/mod.toml",
        "sdk/examples/lua_vehicle_lifecycle/scripts/init.lua",
        "sdk/examples/lua_vehicle_lifecycle/README.md",
    },
}

FORBIDDEN_PREFIXES_BY_PROFILE = {
    "sdk": ("sdk/examples/",),
}

REQUIRED_ENTRIES_SINCE_0_8_10 = {
    "sdk": {"sdk/docs/PLAYER_AND_ECONOMY.md"},
    "sdk-examples": {
        "sdk/docs/PLAYER_AND_ECONOMY.md",
        "sdk/examples/lua_credit_manager/mod.toml",
        "sdk/examples/lua_credit_manager/scripts/init.lua",
        "sdk/examples/lua_credit_manager/README.md",
    },
}

PAINT_EXAMPLE_ENTRIES = {
    "sdk/examples/lua_workshop_teal/mod.toml",
    "sdk/examples/lua_workshop_teal/scripts/init.lua",
    "sdk/examples/lua_workshop_teal/README.md",
}

TRAINER_EXAMPLE_ENTRIES = {
    "sdk/examples/lua_trainer/mod.toml",
    "sdk/examples/lua_trainer/scripts/init.lua",
    "sdk/examples/lua_trainer/README.md",
}

def verify_release_bundle(
    archive_path: Path,
    checksum_path: Path | None = None,
    profile: str = "release-win64",
) -> str:
    if profile not in REQUIRED_ENTRIES_BY_PROFILE:
        raise ValueError(f"Unsupported verification profile: {profile}")
    archive_path = Path(archive_path)
    checksum_path = Path(checksum_path or f"{archive_path}.sha256")

    try:
        with zipfile.ZipFile(archive_path) as bundle:
            names = [entry.filename.replace("\\", "/") for entry in bundle.infolist()]
            if len(names) != len(set(names)):
                raise ValueError("Release ZIP contains duplicate paths.")
            if any(set(name.lower().split("/")) & {".codex", "steamcmd", "steamcmd.exe"} for name in names):
                raise ValueError("Release ZIP contains local Codex or SteamCMD files.")
            damaged = bundle.testzip()
            if damaged is not None:
                raise ValueError(f"Release ZIP contains a damaged entry: {damaged}")
    except (OSError, zipfile.BadZipFile) as exc:
        raise ValueError(f"Cannot read release ZIP: {exc}") from exc

    required = REQUIRED_ENTRIES_BY_PROFILE[profile]
    version = re.search(r"-v(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?\.zip$", archive_path.name)
    if version:
        version_number = tuple(map(int, version.groups()[:3]))
        if version_number >= (0, 8, 10):
            required = required | REQUIRED_ENTRIES_SINCE_0_8_10.get(profile, set())
        early_0_8_10 = version_number == (0, 8, 10) and version[4] in {"dev1", "dev2", "dev3", "dev4"}
        if profile == "sdk-examples" and version_number >= (0, 8, 10) and not early_0_8_10:
            required = required | PAINT_EXAMPLE_ENTRIES
        if profile == "sdk-examples" and version_number >= (0, 8, 11):
            required = required | TRAINER_EXAMPLE_ENTRIES
    missing = sorted(required - set(names))
    if missing:
        raise ValueError(f"Release ZIP ({profile}) is missing required entries: {', '.join(missing)}")

    forbidden_prefixes = FORBIDDEN_PREFIXES_BY_PROFILE.get(profile, ())
    if forbidden_prefixes:
        unexpected = sorted(
            name for name in names if any(name.startswith(prefix) for prefix in forbidden_prefixes)
        )
        if unexpected:
            raise ValueError(
                f"Release ZIP ({profile}) contains unexpected entries: {', '.join(unexpected)}"
            )

    try:
        fields = checksum_path.read_text(encoding="ascii").split()
    except (OSError, UnicodeError) as exc:
        raise ValueError(f"Cannot read release checksum: {exc}") from exc
    if (len(fields) != 2 or not re.fullmatch(r"[0-9a-fA-F]{64}", fields[0])
            or fields[1] != archive_path.name):
        raise ValueError("Release checksum file must contain the ZIP SHA-256 and its filename.")

    digest = hashlib.sha256()
    with archive_path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    actual = digest.hexdigest()
    if not hmac.compare_digest(fields[0].lower(), actual):
        raise ValueError("Release ZIP does not match its SHA-256 checksum.")
    return actual


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--checksum", type=Path)
    parser.add_argument(
        "--profile",
        choices=sorted(REQUIRED_ENTRIES_BY_PROFILE),
        default="release-win64",
    )
    args = parser.parse_args()
    try:
        digest = verify_release_bundle(args.archive, args.checksum, profile=args.profile)
    except (OSError, ValueError) as exc:
        print(f"release verification failed: {exc}", file=sys.stderr)
        return 2
    print(f"Release ZIP verified ({args.profile}): {args.archive.name} (SHA-256 {digest})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
