"""Synchronize and validate SDK metadata, docs, templates, and examples with ModLoader VERSION."""

from __future__ import annotations

import argparse
import re
import sys
import tomllib
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
VERIFIED_STEAM_BUILDS = ("27140130", "27184849")
STEAM_APP_ID = "5275590"

META_BLOCK_RE = re.compile(
    r"<!-- sdk-meta-start -->.*?<!-- sdk-meta-end -->",
    re.DOTALL,
)
VERSION_IN_CONFIG_RE = re.compile(r"""^VERSION\s*=\s*['"]([^'"]+)['"]""", re.MULTILINE)
VERSION_IN_HEADER_RE = re.compile(r'^#define\s+MODLOADER_VERSION\s+"([^"]+)"', re.MULTILINE)
DT_LUA_HEADER_RE = re.compile(
    r"^--- DirtTown ModLoader SDK [^\r\n]+$",
    re.MULTILINE,
)
TEMPLATE_INIT_HEADER_RE = re.compile(
    r"^-- DirtTown ModLoader SDK [^\r\n]+$",
    re.MULTILINE,
)
MIN_LOADER_RE = re.compile(r'^(min_loader_version\s*=\s*)"[^"]+"', re.MULTILINE)
TESTED_BUILDS_RE = re.compile(r"^(tested_game_builds\s*=\s*)\[[^\]]*\]", re.MULTILINE)


def read_loader_version(root: Path = ROOT) -> str:
    text = (root / "src/loader/config.py").read_text(encoding="utf-8")
    match = VERSION_IN_CONFIG_RE.search(text)
    if not match:
        raise ValueError("Could not locate VERSION in src/loader/config.py")
    return match.group(1)


def read_hook_version(root: Path = ROOT) -> str:
    text = (root / "src/hook/state.hpp").read_text(encoding="utf-8")
    match = VERSION_IN_HEADER_RE.search(text)
    if not match:
        raise ValueError("Could not locate MODLOADER_VERSION in src/hook/state.hpp")
    return match.group(1)


def base_semver(version: str) -> str:
    return version.split("-", 1)[0]


def render_meta_block(version: str, builds: tuple[str, ...] = VERIFIED_STEAM_BUILDS) -> str:
    builds_md = ", ".join(f"`{b}`" for b in builds)
    return (
        "<!-- sdk-meta-start -->\n"
        f"- **SDK / ModLoader Version:** `{version}`\n"
        f"- **Verified Steam Builds (App ID `{STEAM_APP_ID}`):** {builds_md}\n"
        "<!-- sdk-meta-end -->"
    )


def render_builds_toml(builds: tuple[str, ...] = VERIFIED_STEAM_BUILDS) -> str:
    return "[" + ", ".join(f'"{b}"' for b in builds) + "]"


def _sync_text(path: Path, transform, write: bool) -> bool:
    original = path.read_text(encoding="utf-8")
    updated = transform(original)
    if updated == original:
        return False
    if write:
        newline = "\r\n" if "\r\n" in original else "\n"
        normalized = updated.replace("\r\n", "\n")
        path.write_text(normalized, encoding="utf-8", newline=newline)
    return True


def sync_sdk(root: Path = ROOT, write: bool = True) -> list[str]:
    """Update synced SDK files (when write=True) and return relative paths that changed/drifted."""
    version = read_loader_version(root)
    base_ver = base_semver(version)
    meta_block = render_meta_block(version)
    builds_toml = render_builds_toml()
    changed: list[str] = []

    meta_files = (
        root / "sdk/README.md",
        root / "sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md",
        root / "sdk/templates/README.md",
    )
    for path in meta_files:
        def _replace_meta(text: str) -> str:
            if not META_BLOCK_RE.search(text):
                raise ValueError(f"Missing <!-- sdk-meta-start/end --> block in {path.relative_to(root)}")
            return META_BLOCK_RE.sub(meta_block, text, count=1)

        if _sync_text(path, _replace_meta, write):
            changed.append(path.relative_to(root).as_posix())

    dt_lua = root / "sdk/lua/dt.lua"
    if _sync_text(
        dt_lua,
        lambda t: DT_LUA_HEADER_RE.sub(
            f"--- DirtTown ModLoader SDK {version} — Lua 5.4 type definitions (LuaLS / EmmyLua).",
            t,
            count=1,
        ),
        write,
    ):
        changed.append(dt_lua.relative_to(root).as_posix())

    tpl_init = root / "sdk/templates/init.lua"
    if _sync_text(
        tpl_init,
        lambda t: TEMPLATE_INIT_HEADER_RE.sub(
            f"-- DirtTown ModLoader SDK {version} Lua 5.4 starter script",
            t,
            count=1,
        ),
        write,
    ):
        changed.append(tpl_init.relative_to(root).as_posix())

    tpl_toml = root / "sdk/templates/mod.toml"
    def _sync_tpl_toml(text: str) -> str:
        text = MIN_LOADER_RE.sub(rf'\1"{base_ver}"', text, count=1)
        text = TESTED_BUILDS_RE.sub(rf"\1{builds_toml}", text, count=1)
        return text

    if _sync_text(tpl_toml, _sync_tpl_toml, write):
        changed.append(tpl_toml.relative_to(root).as_posix())

    examples_dir = root / "sdk/examples"
    if examples_dir.is_dir():
        for mod_toml in sorted(examples_dir.glob("*/mod.toml")):
            if _sync_text(
                mod_toml,
                lambda t: TESTED_BUILDS_RE.sub(rf"\1{builds_toml}", t, count=1),
                write,
            ):
                changed.append(mod_toml.relative_to(root).as_posix())

    return changed


def check_sdk_consistency(root: Path = ROOT) -> list[str]:
    """Validate version parity, evergreen docs, templates, examples, and LuaLS capabilities."""
    errors: list[str] = []

    loader_ver = read_loader_version(root)
    hook_ver = read_hook_version(root)
    if loader_ver != hook_ver:
        errors.append(
            f"Version mismatch: src/loader/config.py ({loader_ver}) != src/hook/state.hpp ({hook_ver})"
        )

    try:
        drifted = sync_sdk(root, write=False)
        for rel in drifted:
            errors.append(f"SDK metadata out of sync in {rel} (run: python scripts/sync_sdk.py)")
    except ValueError as exc:
        errors.append(str(exc))

    docs_dir = root / "sdk/docs"
    versioned_docs = sorted(p.name for p in docs_dir.glob("SDK_*.md"))
    if versioned_docs:
        errors.append(
            f"Per-version SDK docs are disallowed ({', '.join(versioned_docs)}); "
            "update sdk/docs/CAPABILITIES_AND_COMPATIBILITY.md instead."
        )

    sdk_readme = (root / "sdk/README.md").read_text(encoding="utf-8")
    for doc_file in sorted(docs_dir.glob("*.md")):
        link = f"docs/{doc_file.name}"
        if link not in sdk_readme:
            errors.append(f"sdk/README.md does not link {link}")
    for linked_doc in sorted(set(re.findall(r"\((docs/[A-Za-z0-9_.-]+\.md)\)", sdk_readme))):
        if not (root / "sdk" / linked_doc).is_file():
            errors.append(f"sdk/README.md links missing doc: {linked_doc}")

    templates_dir = root / "sdk/templates"
    for tpl_file in sorted(p for p in templates_dir.iterdir() if p.is_file()):
        link = f"templates/{tpl_file.name}"
        if link not in sdk_readme:
            errors.append(f"sdk/README.md does not link {link}")

    examples_dir = root / "sdk/examples"
    for example_dir in sorted(p for p in examples_dir.iterdir() if p.is_dir()):
        rel_link = f"examples/{example_dir.name}/"
        if rel_link not in sdk_readme:
            errors.append(f"sdk/README.md does not list example {rel_link}")
        readme_path = example_dir / "README.md"
        if not readme_path.is_file():
            errors.append(f"Missing README.md in sdk/{rel_link}")
        manifest_path = example_dir / "mod.toml"
        if not manifest_path.is_file():
            errors.append(f"Missing mod.toml in sdk/{rel_link}")
            continue
        try:
            manifest = tomllib.loads(manifest_path.read_text(encoding="utf-8"))
        except Exception as exc:
            errors.append(f"Invalid TOML in sdk/{rel_link}mod.toml: {exc}")
            continue
        mod_sec = manifest.get("mod")
        compat_sec = manifest.get("compatibility")
        if not isinstance(mod_sec, dict):
            errors.append(f"Missing [mod] section in sdk/{rel_link}mod.toml")
        else:
            for key in ("id", "name", "version", "author", "description"):
                if not str(mod_sec.get(key, "")).strip():
                    errors.append(f"Missing mod.{key} in sdk/{rel_link}mod.toml")
        if not isinstance(compat_sec, dict):
            errors.append(f"Missing [compatibility] section in sdk/{rel_link}mod.toml")
        else:
            if not str(compat_sec.get("min_loader_version", "")).strip():
                errors.append(f"Missing compatibility.min_loader_version in sdk/{rel_link}mod.toml")
            if not isinstance(compat_sec.get("required_capabilities"), list):
                errors.append(f"Missing compatibility.required_capabilities list in sdk/{rel_link}mod.toml")
            if tuple(compat_sec.get("tested_game_builds", [])) != VERIFIED_STEAM_BUILDS:
                errors.append(
                    f"compatibility.tested_game_builds mismatch in sdk/{rel_link}mod.toml "
                    f"(expected {list(VERIFIED_STEAM_BUILDS)})"
                )

    source = (root / "src/hook/script_host.cpp").read_text(encoding="utf-8")
    native_caps = set(re.findall(r'strcmp\(cap, "([a-z0-9_]+)"\)', source))
    luals = (root / "sdk/lua/dt.lua").read_text(encoding="utf-8")
    decl = next((line for line in luals.splitlines() if line.startswith("---@param capability ")), "")
    documented_caps = set(re.findall(r'"([a-z0-9_]+)"', decl))
    if native_caps != documented_caps:
        missing_in_lua = sorted(native_caps - documented_caps)
        extra_in_lua = sorted(documented_caps - native_caps)
        errors.append(
            f"sdk/lua/dt.lua capabilities mismatch: missing={missing_in_lua}, extra={extra_in_lua}"
        )

    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check",
        action="store_true",
        help="Check SDK version alignment and structure without modifying files.",
    )
    args = parser.parse_args()

    if args.check:
        errors = check_sdk_consistency(ROOT)
        if errors:
            for err in errors:
                print(f"SDK check failed: {err}", file=sys.stderr)
            return 2
        print(
            f"SDK consistency OK (version {read_loader_version(ROOT)}, "
            f"builds {', '.join(VERIFIED_STEAM_BUILDS)})."
        )
        return 0

    changed = sync_sdk(ROOT, write=True)
    if changed:
        print("Synced SDK files:")
        for rel in changed:
            print(f"  - {rel}")
    else:
        print("SDK files already up to date.")
    errors = check_sdk_consistency(ROOT)
    if errors:
        for err in errors:
            print(f"SDK check failed: {err}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
