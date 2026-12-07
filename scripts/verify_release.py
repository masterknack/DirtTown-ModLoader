"""Validate the contents and SHA-256 checksum of a ModLoader release or SDK ZIP."""

from __future__ import annotations

import argparse
import hashlib
import hmac
import re
import shutil
import stat
import subprocess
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
        "sdk/docs/VEHICLE_TUNING_MATRIX.md",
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
        "sdk/docs/VEHICLE_TUNING_MATRIX.md",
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

SDK_0_8_11_GUIDE = "sdk/docs/SDK_0_8_11.md"
UNIFIED_SDK_ENTRIES = {
    "sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md",
    "sdk/templates/README.md",
}

TRAINER_EXAMPLE_ENTRIES = {
    "sdk/examples/lua_trainer/mod.toml",
    "sdk/examples/lua_trainer/scripts/init.lua",
    "sdk/examples/lua_trainer/README.md",
}

# Exclusions apply both when collecting tracked SDK files and when checking ZIPs.
FORBIDDEN_COMPONENTS = {
    ".codex", ".git", ".github", ".agents", ".venv", "venv", "__pycache__",
    ".pytest_cache", ".mypy_cache", ".ruff_cache", "cache", ".cache", "node_modules", "steamcmd",
    "steamcmd.exe", "tests", "test", "testing", "tools", "tooling",
}
FORBIDDEN_SUFFIXES = {".pyc", ".pyo", ".pdb", ".pem", ".key", ".pfx", ".p12", ".credentials"}
FORBIDDEN_NAMES = {
    ".env", ".netrc", "_netrc", ".npmrc", ".pypirc", "credentials", "credentials.json",
    "secrets.json", "token.json", "tokens.json", "id_rsa", "id_ed25519",
}


def _unsafe_path(name: str) -> bool:
    parts = name.rstrip("/").split("/")
    return (not name or name.startswith("/") or any(
        not part or part in {".", ".."} or part[-1:] in {" ", "."}
        or any(ord(char) < 32 or char in ':*?"<>|' for char in part)
        or re.fullmatch(r"(?i)(?:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\..*)?", part)
        for part in parts
    ))


def _forbidden_sdk_path(name: str) -> bool:
    parts = name.rstrip("/").lower().split("/")
    leaf = parts[-1]
    return (bool(set(parts) & FORBIDDEN_COMPONENTS) or leaf in FORBIDDEN_NAMES
            or any(part.startswith(("__test_", ".env.")) for part in parts)
            or Path(leaf).suffix in FORBIDDEN_SUFFIXES)


def stage_tracked_sdk(repo_root: str, stage_root: str, include_examples: bool) -> None:
    """Copy only safe Git-tracked SDK files from the current checkout."""
    repo, stage = Path(repo_root), Path(stage_root)
    result = subprocess.run(
        ["git", "-C", str(repo), "ls-files", "-z", "--", "sdk/"],
        check=True, stdout=subprocess.PIPE,
    )
    for raw in result.stdout.split(b"\0"):
        if not raw:
            continue
        name = raw.decode("utf-8", errors="strict")
        if _unsafe_path(name) or _forbidden_sdk_path(name):
            continue
        if not include_examples and name.lower().startswith("sdk/examples/"):
            continue
        source = repo / name
        # Never follow tracked symlinks or an SDK path redirected via a junction.
        for parent in (source, *source.parents):
            if parent == repo:
                break
            attributes = getattr(parent.lstat(), "st_file_attributes", 0)
            if parent.is_symlink() or attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                raise ValueError(f"SDK source contains a link: {name}")
        target = stage / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)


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
            if len(names) != len({name.casefold() for name in names}):
                raise ValueError("Release ZIP contains duplicate paths.")
            if any(set(name.lower().split("/")) & {".codex", "steamcmd", "steamcmd.exe"} for name in names):
                raise ValueError("Release ZIP contains local Codex or SteamCMD files.")
            for entry, name in zip(bundle.infolist(), names):
                mode = entry.external_attr >> 16
                if _unsafe_path(name) or stat.S_ISLNK(mode):
                    raise ValueError(f"Release ZIP contains an unsafe entry: {name}")
                if profile != "release-win64" and _forbidden_sdk_path(name):
                    raise ValueError(f"Release ZIP contains sensitive or test tooling entry: {name}")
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
        early_0_8_11 = version_number == (0, 8, 11) and version[4] in {
            "dev1", "dev2", "dev3", "dev4", "dev5", "dev6", "dev7",
        }
        if profile in {"sdk", "sdk-examples"} and version_number == (0, 8, 11) and not early_0_8_11:
            required = required | {SDK_0_8_11_GUIDE}
        if profile in {"sdk", "sdk-examples"} and version_number >= (0, 8, 13):
            required = required | UNIFIED_SDK_ENTRIES
            versioned_sprawl = sorted(
                name for name in names if re.fullmatch(r"sdk/docs/SDK_\d+_\d+_\d+\.md", name)
            )
            if versioned_sprawl:
                raise ValueError(
                    f"Release ZIP ({profile}) contains deprecated per-version SDK docs: "
                    f"{', '.join(versioned_sprawl)}"
                )
    missing = sorted(required - set(names))
    if missing:
        raise ValueError(f"Release ZIP ({profile}) is missing required entries: {', '.join(missing)}")

    if profile == "release-win64":
        # Directory entries are optional; files must match the shipped contract exactly.
        allowed_dirs = {"modloader/"}
        unexpected = sorted(name for name in names if name not in required and name not in allowed_dirs)
        if unexpected:
            raise ValueError(f"Release ZIP ({profile}) contains unexpected entries: {', '.join(unexpected)}")
    else:
        unexpected = sorted(name for name in names if name not in {"LICENSE", "README.md", "sdk/"}
                            and not name.startswith("sdk/"))
        if unexpected:
            raise ValueError(f"Release ZIP ({profile}) contains unexpected entries: {', '.join(unexpected)}")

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
