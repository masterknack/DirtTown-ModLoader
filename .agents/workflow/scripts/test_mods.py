"""Package ordinary SDK examples for manual verification and track temporary copies."""
import argparse
import io
import json
from pathlib import Path
import tempfile
import tomllib
import uuid
from zipfile import ZIP_DEFLATED, ZipFile

from local_deployment import current_hash, file_hash, installation_lock, safe_path, validate_game
from steam_build_monitor import atomic_write

ROOT = Path(__file__).resolve().parents[3]
STATE = ROOT / ".codex/state/temporary-mods"


def package(example):
    source = safe_path(ROOT / "sdk/examples" / example)
    mod = tomllib.loads(safe_path(source / "mod.toml").read_text(encoding="utf-8"))["mod"]
    if not mod.get("id"):
        raise ValueError("SDK example has no mod ID")
    buffer = io.BytesIO()
    with ZipFile(buffer, "w", ZIP_DEFLATED) as archive:
        for path in sorted(source.rglob("*")):
            safe_path(path)
            if path.is_file():
                archive.write(path, path.relative_to(source).as_posix())
    return buffer.getvalue()


def prepare(example, installation):
    bundle = package(example)
    record = json.loads(safe_path(installation.absolute()).read_text(encoding="utf-8"))
    root = validate_game(Path(record["root"]), record["branch"], record["build_id"],
                         record["game_sha"], record["archive_sha"], record["depots"],
                         record["staging_receipt"])
    mods = safe_path(root / "mods")
    with installation_lock(root):
        if any(current_hash(root / name) != digest for name, digest in record["build"]["sha256"].items()):
            raise ValueError("The recorded ModLoader build is not installed")
        # A ZIP name does not override the manifest ID. Let the normal loader
        # keep its existing duplicate-ID policy and never replace a user copy.
        mods.mkdir(exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=mods, prefix=f"__test_{example}_",
                                         suffix=".zip", delete=False) as stream:
            target = Path(stream.name)
            stream.write(bundle)
        receipt = safe_path(STATE / f"{uuid.uuid4().hex}.json")
        try:
            atomic_write(receipt, {"root": str(root), "name": target.name, "sha256": file_hash(target),
                                   "commit": record["build"]["commit"], "example": example})
        except (OSError, ValueError):
            target.unlink()
            raise
    print(f"Temporary mod: {target}\nCleanup record: {receipt}")


def cleanup(receipt):
    receipt = safe_path(receipt.absolute())
    if receipt.parent != safe_path(STATE):
        raise ValueError("Expected an owned temporary mod receipt")
    record = json.loads(receipt.read_text(encoding="utf-8"))
    name = record["name"]
    if Path(name).name != name or not name.startswith("__test_") or not name.endswith(".zip"):
        raise ValueError("Invalid owned test ZIP name")
    root = safe_path(Path(record["root"]))
    with installation_lock(root):
        mod = safe_path(root / "mods" / name)
        digest = current_hash(mod)
        if digest is not None:
            if digest != record["sha256"]:
                raise ValueError("Test mod has changed. Preserving it.")
            mod.unlink()
        receipt.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    pack = sub.add_parser("prepare")
    pack.add_argument("example", choices=sorted(p.parent.name for p in (ROOT / "sdk/examples").glob("*/mod.toml")))
    pack.add_argument("--installation", type=Path, required=True)
    clean = sub.add_parser("cleanup")
    clean.add_argument("receipt", type=Path)
    args = parser.parse_args()
    try:
        if args.action == "prepare":
            prepare(args.example, args.installation)
        else:
            cleanup(args.receipt)
    except (OSError, ValueError, KeyError, RuntimeError) as exc:
        parser.exit(2, f"Temporary mod operation blocked: {exc}\n")


if __name__ == "__main__":
    main()
