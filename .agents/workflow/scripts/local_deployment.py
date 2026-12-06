"""Install the two production binaries or roll back a recorded installation."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import csv
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src"))
from loader.config import has_recovery_artifacts, lock
from steam_build_monitor import parse_keyvalues_object

FILES = ("modloader_dt.exe", "modloader/dt_hook.dll")


def safe_path(path):
    for part in (*reversed(path.parents), path):
        try:
            info = part.lstat()
        except FileNotFoundError:
            continue
        if stat.S_ISLNK(info.st_mode) or (
            getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
        ):
            raise ValueError(f"Refusing a linked path: {part}")
    return path


def file_hash(path):
    safe_path(path)
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def current_hash(path):
    safe_path(path)
    return file_hash(path) if path.exists() else None


def require_stopped():
    output = subprocess.check_output(
        ["tasklist.exe", "/FO", "CSV", "/NH"], text=True, errors="replace"
    )
    processes = [row for row in csv.reader(output.splitlines()) if len(row) == 5]
    if not processes:
        raise ValueError("Could not verify the Windows process list")
    if any(row[0].lower() in {"dirttown.exe", "modloader_dt.exe", "update-worker.exe"} for row in processes):
        raise ValueError("Close Dirt Town and ModLoader before installing or rolling back")


def validate_game(root, branch, build_id, game_sha, archive_sha, depots, staging_receipt=None):
    if not depots:
        raise ValueError("No reviewed Windows depot manifests")
    root = safe_path(root.absolute()).resolve(strict=True)
    in_steam = root.parent.name.lower() == "common" and root.parent.parent.name.lower() == "steamapps"
    if in_steam:
        if branch != "public":
            raise ValueError("Staging requires a separate directory outside steamapps/common")
        manifest = safe_path(root.parent.parent / "appmanifest_5275590.acf")
        raw = manifest.read_text(encoding="utf-8-sig")
        state = parse_keyvalues_object(raw, raw.index("{"))
        expected = {"appid": "5275590", "installdir": root.name, "StateFlags": "4", "buildid": build_id}
        if (
            any(state.get(key) != value for key, value in expected.items())
            or any(state.get(group, {}).get("BetaKey", "public") != "public"
                   for group in ("UserConfig", "MountedConfig"))
            or any(state.get("InstalledDepots", {}).get(depot, {}).get("manifest") != digest
                   for depot, digest in depots.items())
        ):
            raise ValueError("Steam installation is not the fully installed reviewed public build")
    elif branch != "staging" or staging_receipt != {
        "root": str(root), "build_id": build_id, "depots": depots,
        "game_sha256": game_sha, "archive_sha256": archive_sha,
    }:
        raise ValueError("Expected a matching staging download record and isolated directory")
    if file_hash(root / "dirttown.exe") != game_sha or file_hash(root / "data.pack") != archive_sha:
        raise ValueError("Game files differ from the reviewed executable or archive")
    return root


@contextmanager
def installation_lock(root):
    require_stopped()
    for name in ("modloader/modloader.lock", "modloader.lock", "modloader/.updates/pending.json"):
        safe_path(root / name)
    with lock(root):
        if (root / "modloader/.updates/pending.json").exists() or has_recovery_artifacts(root):
            raise ValueError("An update or game archive recovery is pending")
        yield


def copy_verified(source, target, digest):
    safe_path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=target.parent, prefix=".dt-install-", delete=False) as staging:
        path = Path(staging.name)
    try:
        shutil.copyfile(source, path)
        if file_hash(path) != digest:
            raise ValueError(f"Hash mismatch while staging {target.name}")
        os.replace(path, target)
    finally:
        path.unlink(missing_ok=True)


def restore_files(root, receipt_dir, before, installed, paths):
    for name in paths:
        target = root / name
        if current_hash(target) != installed[name]:
            raise ValueError(f"Refusing to overwrite changed file: {target}")
        if before[name] is None:
            target.unlink()
        else:
            copy_verified(receipt_dir / name, target, before[name])
        if current_hash(target) != before[name]:
            raise ValueError(f"Rollback verification failed: {target}")


def install(output, root, receipt_dir, *, branch, build_id, game_sha, archive_sha, depots, build, staging_receipt=None):
    root = validate_game(root, branch, build_id, game_sha, archive_sha, depots, staging_receipt)
    installed = build["sha256"]
    if set(installed) != set(FILES) or any(
        file_hash(output / name) != installed[name] for name in FILES
    ):
        raise ValueError("Production artifact inventory or SHA-256 mismatch")
    with installation_lock(root):
        before = {name: current_hash(root / name) for name in FILES}
        receipt_dir.mkdir(parents=True)
        for name, old_digest in before.items():
            if old_digest is not None:
                copy_verified(root / name, receipt_dir / name, old_digest)
        receipt = receipt_dir / "installation.json"
        record = {"root": str(root), "branch": branch, "build_id": build_id,
                  "game_sha": game_sha, "archive_sha": archive_sha, "depots": depots,
                  "staging_receipt": staging_receipt, "before": before, "build": build}
        receipt.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
        print(f"Installation rollback record: {receipt}", flush=True)
        require_stopped()
        changed = []
        try:
            for name in FILES:
                require_stopped()
                if current_hash(root / name) != before[name]:
                    raise ValueError(f"Target changed during installation: {name}")
                copy_verified(output / name, root / name, installed[name])
                changed.append(name)
            if any(file_hash(root / name) != installed[name] for name in FILES):
                raise ValueError("Installed artifact verification failed")
        except (OSError, ValueError):
            restore_files(root, receipt_dir, before, installed, reversed(changed))
            raise
    return receipt


def rollback(receipt):
    receipt = safe_path(receipt.absolute())
    record = json.loads(receipt.read_text(encoding="utf-8"))
    root = validate_game(Path(record["root"]), record["branch"], record["build_id"],
                         record["game_sha"], record["archive_sha"], record["depots"], record["staging_receipt"])
    before, installed = record["before"], record["build"]["sha256"]
    with installation_lock(root):
        changed = []
        for name in FILES:
            digest = current_hash(root / name)
            if digest != before[name] and digest != installed[name]:
                raise ValueError(f"Refusing to overwrite changed file: {root / name}")
            if before[name] is not None and file_hash(receipt.parent / name) != before[name]:
                raise ValueError(f"Rollback backup hash mismatch: {name}")
            if digest != before[name]:
                changed.append(name)
        require_stopped()
        restore_files(root, receipt.parent, before, installed, changed)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rollback", type=Path, required=True)
    try:
        rollback(parser.parse_args().rollback)
        print("Rollback verified")
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.SubprocessError) as exc:
        parser.exit(2, f"Rollback blocked: {exc}\n")
