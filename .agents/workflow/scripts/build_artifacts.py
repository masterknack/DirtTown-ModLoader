"""Verify and retain complete local release directories."""
from datetime import datetime
import hashlib
import json
from pathlib import Path
import re
import sys
from zipfile import ZipFile

from local_deployment import FILES, file_hash, safe_path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "scripts"))
from verify_release import verify_release_bundle

MANIFEST = "build-manifest.json"
SUMS = "SHA256SUMS"
PRODUCTION = {
    "platform": "windows-x64",
    "native": "MinGW-w64 -O2, static runtimes",
    "launcher": "PyInstaller --onefile --console",
}


def packages(version):
    result = {"release-win64": f"DirtTown-ModLoader-v{version}-win64.zip"}
    if "-dev" not in version:
        result.update({
            "sdk": f"DirtTown-ModLoader-SDK-v{version}.zip",
            "sdk-examples": f"DirtTown-ModLoader-SDK-Examples-v{version}.zip",
        })
    return result


def payloads(version):
    result = set(FILES)
    for name in packages(version).values():
        result.update((name, f"{name}.sha256"))
    if "-dev" not in version:
        result.add("release-notes.md")
    return sorted(result)


def inventory(root):
    safe_path(root)
    entries = []
    for path in root.iterdir():
        safe_path(path)
        if path.name == "modloader" and path.is_dir():
            entries.extend(path.iterdir())
        else:
            entries.append(path)
    for path in entries:
        if not safe_path(path).is_file():
            raise ValueError(f"Unexpected artifact entry: {path}")
    return {path.relative_to(root).as_posix() for path in entries}


def checksums(hashes):
    return "".join(f"{digest}  {name}\n" for name, digest in sorted(hashes.items()))


def verify_retained(root, version, commit):
    names = inventory(root)
    expected = set(payloads(version)) | {MANIFEST, SUMS}
    if names != expected:
        raise ValueError(f"Artifact inventory mismatch. Missing: {sorted(expected - names)}. "
                         f"Unexpected: {sorted(names - expected)}.")
    manifest = json.loads((root / MANIFEST).read_text(encoding="utf-8"))
    if not isinstance(manifest, dict):
        raise ValueError("Build manifest must be a JSON object")
    game = manifest.get("game")
    tests = manifest.get("tests")
    provenance = manifest.get("provenance")
    if (manifest.get("schema") != 1 or manifest.get("version") != version
            or manifest.get("commit") != commit or not re.fullmatch(r"[a-f0-9]{40}(?:[a-f0-9]{24})?", commit)
            or manifest.get("production") != PRODUCTION
            or not isinstance(game, dict) or game.get("branch") not in ("public", "staging")
            or not isinstance(game.get("build_id"), str) or not re.fullmatch(r"[0-9]+", game["build_id"])
            or not isinstance(tests, dict) or not tests
            or any(not isinstance(result, dict) or result.get("status") not in
                   ("passed", "failed", "not_run", "unknown") for result in tests.values())
            or not isinstance(provenance, dict) or not provenance.get("kind")):
        raise ValueError("Build manifest metadata mismatch")
    built_at = manifest.get("built_at")
    if not isinstance(built_at, str) or datetime.fromisoformat(built_at).utcoffset() is None:
        raise ValueError("Build timestamp must include a timezone")
    hashes = {name: file_hash(root / name) for name in payloads(version)}
    if (root / SUMS).read_text(encoding="ascii") != checksums(hashes):
        raise ValueError("Artifact SHA-256 sums do not match")
    if manifest.get("sha256") != hashes | {SUMS: file_hash(root / SUMS)}:
        raise ValueError("Build manifest SHA-256 inventory does not match")
    for profile, name in packages(version).items():
        verify_release_bundle(root / name, profile=profile)
    with ZipFile(root / packages(version)["release-win64"]) as bundle:
        zip_names = {name.replace("\\", "/"): name for name in bundle.namelist()}
        for name in FILES:
            with bundle.open(zip_names[name]) as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != hashes[name]:
                    raise ValueError(f"Installer file differs from its ZIP entry: {name}")
    return manifest


def require_unused(target):
    if safe_path(target).exists():
        raise ValueError(f"Artifact destination already exists: {target}. Preserve and audit it explicitly.")


def retain(root, target, metadata):
    """Make a version visible only after its full staging directory passes verification."""
    require_unused(target)
    version, commit = metadata["version"], metadata["commit"]
    if target.name != f"v{version}":
        raise ValueError("Artifact destination does not match the manifest version")
    hashes = {name: file_hash(root / name) for name in payloads(version)}
    with safe_path(root / SUMS).open("x", encoding="ascii", newline="\n") as stream:
        stream.write(checksums(hashes))
    manifest = metadata | {"schema": 1, "sha256": hashes | {SUMS: file_hash(root / SUMS)}}
    with safe_path(root / MANIFEST).open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(manifest, stream, indent=2)
        stream.write("\n")
    verify_retained(root, version, commit)
    require_unused(target)
    # Both paths are on the primary checkout's volume. Windows rename fails
    # if another process published the destination first.
    root.rename(target)
    return verify_retained(target, version, commit)
