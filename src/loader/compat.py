"""Game-build compatibility layer, cross-version anchor scanner, and external profile loader.

Speeds up porting DirtTown ModLoader to new Steam updates while preserving strict
fail-closed validation: every RVA in a discovered or external compatibility profile
must stay inside `.text` and carry verified prologue/instruction signature bytes.
"""
import hashlib
import json
import re
import struct
from pathlib import Path

from .config import (
    FULL_GAME_27140130_SHA256,
    FULL_GAME_27184849_SHA256,
    SUPPORTED_HOOK_GAME_SHA256,
    mod_dir,
)
from .pe_scan import (
    parse_aob_pattern,
    probe_game_executable,
    scan_unique_aob,
)

COMPAT_SCHEMA = 1
_SHA256_RE = re.compile(r'^[0-9a-f]{64}$')
_HEX_BYTES_RE = re.compile(r'^(?:[0-9a-fA-F]{2}(?:\s+[0-9a-fA-F]{2})*)$')

KNOWN_BUILDS = {
    SUPPORTED_HOOK_GAME_SHA256: 'demo',
    FULL_GAME_27140130_SHA256: '27140130',
    FULL_GAME_27184849_SHA256: '27184849',
}

# Cross-version AOB for the in-game ESC pause card action-button loop.
# Captures SetCursorScreenPos (+0x25) and MenuButton (+0x42) directly from the loop body!
ESC_MENU_BUTTON_LOOP_AOB = (
    '80 7B 0C 00 74 05 E8 ?? ?? ?? ?? '
    'C5 FA 7E 43 10 48 8D 8C 24 ?? ?? ?? ?? C5 F8 58 C6 '
    'C5 F8 13 84 24 ?? ?? ?? ?? E8 ?? ?? ?? ?? '
    '48 8B 0B C5 F8 10 DF 45 31 C0 BA 01 00 00 00 '
    '48 C7 44 24 20 00 00 00 00 E8 ?? ?? ?? ?? 84 C0 74'
)

UI_PROFILE_FIELDS = (
    'menu_button',
    'same_line',
    'settings_setup',
    'get_io',
    'set_next_pos',
    'set_next_size',
    'imgui_begin',
    'imgui_end',
    'begin_child',
    'end_child',
    'panel_frame_begin',
    'panel_frame_end',
    'panel_theme_kind',
    'panel_header',
    'close_button',
    'measure_text',
    'draw_text',
    'panel_footer',
    'get_draw_list',
    'get_font_size',
    'get_cursor',
    'set_cursor',
    'get_avail',
    'dummy',
    'add_rect_filled',
    'quit_branch',
    'esc_menu_branch',
)


def compat_dir(root, create=False):
    folder = mod_dir(root) / 'compat'
    if folder.is_symlink():
        raise ValueError(f'Compatibility directory must not be a symlink: {folder}')
    if create:
        folder.mkdir(parents=True, exist_ok=True)
    return folder


def _parse_pe_sections(data):
    if len(data) < 0x100 or data[:2] != b'MZ':
        raise ValueError('Not a valid Windows PE executable')
    pe_off = struct.unpack_from('<I', data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off:pe_off + 4] != b'PE\0\0':
        raise ValueError('Missing PE signature')
    num_sections = struct.unpack_from('<H', data, pe_off + 6)[0]
    opt_size = struct.unpack_from('<H', data, pe_off + 20)[0]
    sec_off = pe_off + 24 + opt_size
    sections = []
    for i in range(num_sections):
        off = sec_off + i * 40
        if off + 40 > len(data):
            break
        name = data[off:off + 8].rstrip(b'\0').decode('ascii', 'ignore')
        vsize, vaddr, rsize, rptr = struct.unpack_from('<IIII', data, off + 8)
        sections.append((name, vaddr, max(vsize, rsize), rptr, rsize))
    return sections


def _rva_to_off(sections, rva):
    for _, va, _, rp, rs in sections:
        if va <= rva < va + rs:
            return rp + (rva - va)
    return None


def _read_cstr(data, sections, rva):
    off = _rva_to_off(sections, rva)
    if off is None:
        return None
    end = data.find(b'\0', off, min(len(data), off + 96))
    if end < 0:
        return None
    raw = data[off:end]
    if not raw or not all(32 <= b < 127 for b in raw):
        return None
    return raw.decode('ascii')


def _sig_hex(data, sections, rva, length=8):
    off = _rva_to_off(sections, rva)
    if off is None or off + length > len(data):
        return None
    return ' '.join(f'{b:02X}' for b in data[off:off + length])


def _rel32_target(text_bytes, text_va, idx):
    if idx < 0 or idx + 5 > len(text_bytes) or text_bytes[idx] != 0xE8:
        return None
    rel = struct.unpack_from('<i', text_bytes, idx + 1)[0]
    return text_va + idx + 5 + rel


def discover_anchors(exe_path):
    """Run build-independent AOB + string-XREF anchor discovery on any Dirt Town executable."""
    data = Path(exe_path).read_bytes()
    sections = _parse_pe_sections(data)
    text_sec = next((s for s in sections if s[0] == '.text'), None)
    if text_sec is None:
        return {}
    _, text_va, _, text_rp, text_rs = text_sec
    text_bytes = data[text_rp:text_rp + text_rs]
    anchors = {}

    def record(name, rva, sig_len=8):
        if rva is None or rva < text_va or rva >= text_va + text_rs:
            return
        sig = _sig_hex(data, sections, rva, sig_len)
        if sig:
            anchors[name] = {'rva': f'0x{rva:08X}', 'bytes': sig}

    # 1. ESC pause menu action loop -> esc_menu_branch, menu_button, set_cursor
    esc_off, esc_hits = scan_unique_aob(text_bytes, parse_aob_pattern(ESC_MENU_BUTTON_LOOP_AOB))
    if esc_hits == 1 and esc_off is not None:
        esc_call_idx = esc_off + 0x42
        record('esc_menu_branch', text_va + esc_call_idx, 9)
        set_cursor_rva = _rel32_target(text_bytes, text_va, esc_off + 0x25)
        menu_btn_rva = _rel32_target(text_bytes, text_va, esc_call_idx)
        record('set_cursor', set_cursor_rva, 8)
        record('menu_button', menu_btn_rva, 8)

        # 2. From menu_button, locate Main Menu quit_branch ('quit' loaded into RCX right before CALL menu_button)
        if menu_btn_rva is not None:
            for i in range(len(text_bytes) - 9):
                if text_bytes[i] != 0xE8:
                    continue
                if _rel32_target(text_bytes, text_va, i) != menu_btn_rva:
                    continue
                if text_bytes[i + 5:i + 7] != b'\x84\xC0':
                    continue
                for k in range(max(0, i - 48), max(0, i - 6)):
                    if text_bytes[k:k + 3] == b'\x48\x8D\x0D':
                        disp = struct.unpack_from('<i', text_bytes, k + 3)[0]
                        label = _read_cstr(data, sections, text_va + k + 7 + disp)
                        if label == 'quit':
                            record('quit_branch', text_va + i, 9)
                            break

    # 3. Locate ImGui::Begin via 'esc card' and 'esc menu' string XREFs
    esc_card_rvas = []
    for needle in (b'esc card\0', b'esc menu\0'):
        pos = data.find(needle)
        if pos >= 0:
            for _, va, _, rp, rs in sections:
                if rp <= pos < rp + rs:
                    esc_card_rvas.append(va + (pos - rp))
                    break
    if esc_card_rvas:
        for i in range(len(text_bytes) - 16):
            if text_bytes[i:i + 3] == b'\x48\x8D\x0D':
                disp = struct.unpack_from('<i', text_bytes, i + 3)[0]
                target_str = text_va + i + 7 + disp
                if target_str in esc_card_rvas:
                    for j in range(i + 7, min(len(text_bytes) - 5, i + 28)):
                        if text_bytes[j] == 0xE8:
                            begin_rva = _rel32_target(text_bytes, text_va, j)
                            record('imgui_begin', begin_rva, 8)
                            break
                    if 'imgui_begin' in anchors:
                        break

    return anchors


def validate_external_compat_profile(doc, expected_sha256=None):
    """Validate an external modloader/compat/<sha256>.json document. Returns (errors, normalized)."""
    errors = []
    if not isinstance(doc, dict):
        return ['Compatibility profile root must be a JSON object'], None
    if doc.get('schema') != COMPAT_SCHEMA:
        errors.append(f'Unsupported compatibility profile schema (expected {COMPAT_SCHEMA})')
    sha = doc.get('sha256')
    if not isinstance(sha, str) or not _SHA256_RE.fullmatch(sha.lower()):
        errors.append('Invalid sha256 in compatibility profile')
    elif expected_sha256 and sha.lower() != expected_sha256.lower():
        errors.append(f'Compatibility profile sha256 mismatch ({sha[:12]} != {expected_sha256[:12]})')

    ui_raw = doc.get('ui', {})
    ui_norm = {}
    if not isinstance(ui_raw, dict):
        errors.append('ui field must be an object')
    else:
        for key, entry in ui_raw.items():
            if key not in UI_PROFILE_FIELDS:
                errors.append(f'Unknown ui field {key!r}')
                continue
            if not isinstance(entry, dict):
                errors.append(f'ui.{key} must be an object with rva and bytes')
                continue
            rva_raw = entry.get('rva')
            sig_raw = entry.get('bytes')
            try:
                rva_int = int(rva_raw, 16) if isinstance(rva_raw, str) else int(rva_raw)
            except (TypeError, ValueError):
                rva_int = -1
            if rva_int <= 0 or rva_int >= 0x10000000:
                errors.append(f'Invalid ui.{key}.rva')
                continue
            if not isinstance(sig_raw, str) or not _HEX_BYTES_RE.fullmatch(sig_raw.strip()):
                errors.append(f'Invalid ui.{key}.bytes (expected space-separated hex bytes)')
                continue
            byte_list = sig_raw.strip().split()
            if not (4 <= len(byte_list) <= 16):
                errors.append(f'ui.{key}.bytes must contain 4..16 bytes')
                continue
            ui_norm[key] = {'rva': f'0x{rva_int:08X}', 'bytes': ' '.join(b.upper() for b in byte_list)}

    if errors:
        return errors, None
    return [], {
        'schema': COMPAT_SCHEMA,
        'sha256': sha.lower(),
        'label': str(doc.get('label', 'custom'))[:64],
        'ui': ui_norm,
    }


def load_external_compat_profile(root, exe_sha256):
    """Load and validate modloader/compat/<sha256>.json if present."""
    if not isinstance(exe_sha256, str) or not _SHA256_RE.fullmatch(exe_sha256.lower()):
        return None, []
    path = compat_dir(root, create=False) / f'{exe_sha256.lower()}.json'
    if path.is_symlink():
        return None, [f'Compatibility profile must not be a symlink: {path}']
    if not path.is_file():
        return None, []
    try:
        doc = json.loads(path.read_text(encoding='utf-8'))
    except (OSError, json.JSONDecodeError) as exc:
        return None, [f'Could not parse {path.name}: {exc}']
    errors, norm = validate_external_compat_profile(doc, expected_sha256=exe_sha256)
    return norm, errors


def diagnose_game_build(root, exe_path=None, export_path=None):
    """Inspect dirttown.exe compatibility across all 22 PE domains + cross-version anchors."""
    root = Path(root)
    exe = Path(exe_path) if exe_path else (root / 'dirttown.exe')
    if not exe.is_file():
        raise FileNotFoundError(f'Game executable not found: {exe}')
    probe = probe_game_executable(exe)
    exe_sha = probe.get('sha256') or hashlib.sha256(exe.read_bytes()).hexdigest()
    domains = {k[:-10]: bool(v) for k, v in probe.items() if k.endswith('_supported')}
    supported = sorted(k for k, ok in domains.items() if ok)
    missing = sorted(k for k, ok in domains.items() if not ok)
    anchors = discover_anchors(exe)
    ext_profile, ext_errors = load_external_compat_profile(root, exe_sha)
    known_build = KNOWN_BUILDS.get(exe_sha)

    report = {
        'schema': COMPAT_SCHEMA,
        'exe': str(exe),
        'sha256': exe_sha,
        'known_build': known_build,
        'method': probe.get('method', 'unknown'),
        'supported_count': len(supported),
        'total_domains': len(domains),
        'supported_domains': supported,
        'missing_domains': missing,
        'resource_open_rva': f'0x{probe["resource_open_rva"]:08X}' if probe.get('resource_open_rva') else None,
        'sim_step_rva': f'0x{probe["sim_step_rva"]:08X}' if probe.get('sim_step_rva') else None,
        'input_hook_rva': f'0x{probe["input_hook_rva"]:08X}' if probe.get('input_hook_rva') else None,
        'discovered_anchors': anchors,
        'external_profile_loaded': ext_profile is not None,
        'external_profile_errors': ext_errors,
    }

    if export_path is not None:
        out = Path(export_path)
        out.parent.mkdir(parents=True, exist_ok=True)
        skeleton = {
            'schema': COMPAT_SCHEMA,
            'sha256': exe_sha,
            'label': known_build or f'build-{exe_sha[:8]}',
            'ui': anchors,
        }
        out.write_text(json.dumps(skeleton, indent=2) + '\n', encoding='utf-8')
        report['exported_profile'] = str(out)

    return report


def format_diagnose_report(report):
    lines = [
        f"Executable: {report['exe']}",
        f"SHA-256:    {report['sha256']}",
        f"Profile:    {report['known_build'] or 'unprofiled (new build)'} | method={report['method']}",
        f"PE domains: {report['supported_count']}/{report['total_domains']} verified",
    ]
    if report['missing_domains']:
        lines.append(f"Missing:    {', '.join(report['missing_domains'])}")
    else:
        lines.append('Missing:    none (full support)')
    if report['discovered_anchors']:
        anchor_summary = ', '.join(
            f"{k}={v['rva']}" for k, v in sorted(report['discovered_anchors'].items())
        )
        lines.append(f"Anchors:    {anchor_summary}")
    if report['external_profile_loaded']:
        lines.append('External:   loaded modloader/compat/<sha256>.json')
    elif report['external_profile_errors']:
        lines.append(f"External:   invalid ({'; '.join(report['external_profile_errors'])})")
    if report.get('exported_profile'):
        lines.append(f"Exported:   {report['exported_profile']}")
    return '\n'.join(lines)
