"""Offline PE64 AOB signature and IAT compatibility probe for dirttown.exe."""
from __future__ import annotations

import hashlib
import struct
from pathlib import Path

from .config import SUPPORTED_HOOK_GAME_SHA256

# Must stay synchronized with kResourceOpenAobPattern in src/hook/scanner.cpp.
RESOURCE_OPEN_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 '
    '48 81 EC 28 04 00 00 '
    '48 89 D6 48 8D 54 24 70 49 89 CD '
    'C6 84 24 80 00 00 00 00 '
    '48 8D AC 24 80 00 00 00 '
    '48 C7 44 24 78 00 00 00 00 '
    '48 89 6C 24 70 '
    'E8 ?? ?? ?? ?? '
    '89 C3 84 C0 74 ?? '
    'E8 ?? ?? ?? ?? '
    '49 89 F0 48 8D 54 24 70 48 89 C1 '
    'E8 ?? ?? ?? ??'
)

VERIFIED_RESOURCE_OPEN_RVA = 0x00D1B030
VERIFIED_SIM_STEP_RVA = 0x00BA9A70
VERIFIED_INPUT_ACTIVE_RVA = 0x0029AC30

# Must stay synchronized with src/hook/scanner.cpp.
SIM_STEP_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 '
    '48 81 EC B8 02 00 00 '
    'C5 F8 11 B4 24 10 02 00 00 '
    'C5 F8 11 BC 24 20 02 00 00 '
    'C5 78 11 84 24 30 02 00 00 '
    'C5 78 11 8C 24 40 02 00 00 '
    'C5 78 11 94 24 50 02 00 00 '
    'C5 78 11 9C 24 60 02 00 00 '
    'C5 78 11 A4 24 70 02 00 00 '
    'C5 78 11 AC 24 80 02 00 00 '
    'C5 78 11 B4 24 90 02 00 00 '
    'C5 78 11 BC 24 A0 02 00 00 '
    '48 8D 84 24 9F 01 00 00 '
    '48 89 CB 48 83 E0 E0 '
    '48 89 44 24 58 '
    'E8 ?? ?? ?? ?? '
    '48 89 D9 '
    'E8 ?? ?? ?? ?? '
    'C5 FA 10 35 ?? ?? ?? ?? '
    '48 8B 05 ?? ?? ?? ?? '
    'C5 FA 11 30 '
    'E8 ?? ?? ?? ?? '
    'C5 F9 EF C0 48 89 D9 '
    '48 89 83 B0 F8 00 00 '
    '48 89 83 B8 F8 00 00'
)

SIM_STEP_CALLSITE_AOB = (
    'E8 ?? ?? ?? ?? '
    '48 89 D9 '
    '48 89 84 24 70 06 00 00 '
    'E8 ?? ?? ?? ?? '
    'E8 ?? ?? ?? ?? '
    'C5 BA 5A 05 ?? ?? ?? ?? '
    'C5 33 5C C8 '
    '41 83 C5 01 '
    '48 89 84 24 78 06 00 00 '
    'C6 84 24 C6 05 00 00 01 '
    'C5 79 2F C8'
)

INPUT_EVAL_SLOT_AOB = (
    '48 83 EC 38 '
    'C5 F0 57 C9 '
    '0F B6 41 06 '
    '49 89 D3 49 89 CA '
    '8B 54 24 60 '
    '84 C0 74 36 '
    '3C 02 0F 84 ?? ?? ?? ?? '
    '3C 03 0F 84 ?? ?? ?? ?? '
    '3C 01 0F 84 ?? ?? ?? ??'
)

INPUT_ACTIVE_CHECK_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 '
    '48 83 EC 38 '
    '4C 8B 11 '
    '8D 42 FE '
    '80 FA 06 '
    '4D 89 C5 '
    '41 0F 94 C7 '
    '3C 01 '
    '41 0F 96 C6 '
    '3C 03 '
    '40 0F 96 C7 '
    '45 89 F3 '
    '3C 04 '
    '0F 96 C3 '
    '45 08 FB '
    '0F 85 ?? ?? ?? ?? '
    '80 FA 05 '
    '4C 8D 0D ?? ?? ?? ?? '
    '4C 8D 35 ?? ?? ?? ?? '
    '40 0F 94 C6 '
    '80 FA 04 '
    '4D 8D B9 ?? ?? ?? ??'
)

INPUT_FRAME_CALLSITE_AOB = (
    '48 8D 84 24 70 0F 00 00 '
    '44 89 FA 4C 89 F1 '
    'C4 E1 F9 6E D0 '
    '48 8D 84 24 60 20 00 00 '
    '4C 8D 84 24 60 0C 00 00 '
    'C4 E3 E9 22 C0 01 '
    'C5 FA 7F 84 24 78 0C 00 00 '
    'E8 ?? ?? ?? ?? '
    '84 C0 75 16'
)

MOUSE_GRAB_GATE_AOB = (
    '48 8B 8C 24 F8 98 03 00 '
    'E8 ?? ?? ?? ?? '
    'A8 01 '
    '0F 85 ?? ?? ?? ?? '
    '66 66 2E 0F 1F 84 00 00 00 00 00 '
    '31 C0 '
    '3A 84 24 40 01 00 00 '
    '74 1C '
    '88 84 24 40 01 00 00 '
    '0F B6 94 24 40 01 00 00 '
    '48 8B 8C 24 F8 98 03 00 '
    'E8 ?? ?? ?? ??'
)

MOUSE_FOCUS_GATE_AOB = (
    '48 8B 8C 24 F8 98 03 00 '
    'E8 ?? ?? ?? ?? '
    '48 C1 E8 09 '
    '83 E0 01 '
    'E9 ?? ?? ?? ??'
)

IMGUI_RENDER_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 '
    '48 81 EC B8 00 00 00 0F 11 B4 24 A0 00 00 00 '
    '48 8B 1D ?? ?? ?? ?? 8B 43 04 39 43 08 74 08 E8 ?? ?? ?? ??'
)

CAMERA_DUMP_AOB = (
    'C5 7A 10 93 ?? ?? ?? ?? '
    '4C 8D 84 24 ?? ?? ?? ?? '
    '48 8D 94 24 ?? ?? ?? ?? '
    'C5 78 11 D0 '
    'E8 ?? ?? ?? ?? '
    'C5 7A 10 AB ?? ?? ?? ??'
)

HEIGHT_AT_GRID_AOB = (
    'C5 FA 10 81 ?? ?? ?? ?? '
    'C5 EA 5E D0 C5 F2 5E C8 '
    'C4 E3 69 0A D2 09 C5 FA 2C D2 '
    '2B 91 ?? ?? ?? ?? '
    '41 89 D1 '
    'C4 E3 71 0A C9 09 C5 FA 2C C1 '
    '2B 81 ?? ?? ?? ?? '
    '41 09 C1 78 ?? '
    '44 8B 81 ?? ?? ?? ?? '
    '41 39 C0 7E'
)

HUD_MINIMAP_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC D8 01 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? '
    'C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? '
    'C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? '
    'C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? '
    'C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? '
    'C5 C0 57 FF'
)

HUD_SITE_MAP_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC A8 04 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? '
    'C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? '
    'C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? '
    'C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? '
    'C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? '
    'C5 C8 57 F6'
)

HUD_MISSION_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 02 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? '
    'C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? '
    'C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? '
    'C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? '
    'C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? '
    '48 8B 9C 24 ?? ?? ?? ?? 0F B6 AC 24'
)

HUD_SEAT_AOB = '41 57 41 56 55 57 56 53 48 81 EC 98 07 00 00'

HUD_STICK_CARD_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 78 02 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? '
    'C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? '
    'C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? '
    'C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? '
    'C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? '
    '89 D3'
)

HUD_BRIEF_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 38 01 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? '
    'C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? '
    'C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? '
    'C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? '
    '48 89 CD'
)

IMGUI_SET_NEXT_WINDOW_POS_AOB = (
    '48 8B 05 ?? ?? ?? ?? 48 8B 09 83 88 ?? ?? ?? ?? ?? 48 89 88 ?? ?? ?? ?? 49 8B 08'
)
IMGUI_END_AOB = '57 56 53 48 83 EC 30 48 8B 1D ?? ?? ?? ?? 48 63 B3'
IMGUI_IMAGE_AOB = (
    '41 57 41 56 55 57 56 53 48 81 EC D8 00 00 00 0F 11 B4 24 ?? ?? ?? ?? 0F 11 BC 24'
)
IMGUI_ADD_IMAGE_AOB = '41 56 41 55 41 54 55 57 56 53 48 83 EC 40 8B B4 24'


def parse_aob_pattern(pattern_text: str) -> list[int | None]:
    tokens = pattern_text.split()
    if not tokens:
        raise ValueError('Empty AOB pattern')
    parsed: list[int | None] = []
    for token in tokens:
        if token in {'?', '??'}:
            parsed.append(None)
        elif len(token) == 2:
            parsed.append(int(token, 16))
        else:
            raise ValueError(f'Invalid AOB token: {token!r}')
    if all(item is None for item in parsed):
        raise ValueError('AOB pattern must contain at least one concrete byte')
    return parsed


def scan_unique_aob(data: bytes, pattern: list[int | None]) -> tuple[int | None, int]:
    """Return (offset, match_count). Offset is populated only when match_count == 1."""
    pat_len = len(pattern)
    if pat_len == 0 or len(data) < pat_len:
        return None, 0

    best_start = best_len = 0
    cur_start = cur_len = 0
    for idx, val in enumerate(pattern):
        if val is not None:
            if cur_len == 0:
                cur_start = idx
            cur_len += 1
            if cur_len > best_len:
                best_start, best_len = cur_start, cur_len
        else:
            cur_len = 0
    needle = bytes(pattern[best_start:best_start + best_len])

    matches = 0
    first_offset = None
    pos = 0
    limit = len(data) - pat_len
    while True:
        hit = data.find(needle, pos)
        if hit == -1:
            break
        base = hit - best_start
        if 0 <= base <= limit:
            if all(p is None or data[base + k] == p for k, p in enumerate(pattern)):
                if matches == 0:
                    first_offset = base
                matches += 1
                if matches > 1:
                    return None, matches
        pos = hit + 1
    return (first_offset if matches == 1 else None), matches


def _parse_pe64(data: bytes):
    if len(data) < 0x40 or data[:2] != b'MZ':
        return None
    pe_off = struct.unpack_from('<I', data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off:pe_off + 4] != b'PE\x00\x00':
        return None
    num_sections = struct.unpack_from('<H', data, pe_off + 6)[0]
    opt_size = struct.unpack_from('<H', data, pe_off + 20)[0]
    opt_off = pe_off + 24
    if opt_off + opt_size > len(data) or opt_size < 128:
        return None
    magic = struct.unpack_from('<H', data, opt_off)[0]
    if magic != 0x20B:  # PE32+
        return None
    num_rva = struct.unpack_from('<I', data, opt_off + 108)[0]
    import_rva, import_size = (0, 0)
    if num_rva >= 2 and opt_off + 128 <= len(data):
        import_rva, import_size = struct.unpack_from('<II', data, opt_off + 120)

    sec_table = opt_off + opt_size
    if sec_table + num_sections * 40 > len(data):
        return None
    sections = []
    for i in range(num_sections):
        off = sec_table + i * 40
        name = data[off:off + 8].split(b'\x00', 1)[0].decode('ascii', 'replace')
        vsize, vaddr, rsize, rptr = struct.unpack_from('<IIII', data, off + 8)
        sections.append((name, vaddr, vsize, rptr, rsize))
    return sections, import_rva, import_size


def _rva_to_file_offset(sections, rva: int, total_size: int) -> int | None:
    for _name, vaddr, vsize, rptr, rsize in sections:
        span = max(vsize, rsize)
        if vaddr <= rva < vaddr + span:
            file_off = rptr + (rva - vaddr)
            if 0 <= file_off < total_size:
                return file_off
    return None


def _pe64_imported_names(data: bytes, sections, import_rva: int) -> set[str]:
    names: set[str] = set()
    if import_rva == 0:
        return names
    desc_off = _rva_to_file_offset(sections, import_rva, len(data))
    if desc_off is None:
        return names
    while desc_off + 20 <= len(data):
        orig_first, _ts, _fwd, name_rva, first_thunk = struct.unpack_from('<IIIII', data, desc_off)
        if orig_first == 0 and name_rva == 0 and first_thunk == 0:
            break
        ilt_rva = orig_first or first_thunk
        ilt_off = _rva_to_file_offset(sections, ilt_rva, len(data))
        if ilt_off is not None:
            idx = 0
            while ilt_off + (idx + 1) * 8 <= len(data):
                entry = struct.unpack_from('<Q', data, ilt_off + idx * 8)[0]
                if entry == 0:
                    break
                if (entry & (1 << 63)) == 0:
                    hint_off = _rva_to_file_offset(sections, (entry & 0x7FFFFFFF) + 2, len(data))
                    if hint_off is not None:
                        end = data.find(b'\x00', hint_off, min(len(data), hint_off + 256))
                        if end != -1:
                            names.add(data[hint_off:end].decode('ascii', 'replace'))
                idx += 1
        desc_off += 20
    return names


def probe_game_executable(exe_path: Path | str) -> dict:
    """Check whether dirttown.exe supports Dynamic Overlay (known hash or unique AOB + IAT)."""
    exe_path = Path(exe_path)
    result = {
        'overlay_supported': False,
        'native_menu_supported': False,
        'tick_events_supported': False,
        'input_api_supported': False,
        'cursor_mode_supported': False,
        'world_api_supported': False,
        'camera_api_supported': False,
        'map_api_supported': False,
        'native_hud_api_supported': False,
        'method': 'unsupported',
        'sha256': '',
        'resource_open_rva': None,
        'sim_step_rva': None,
        'input_hook_rva': None,
        'has_iat_allocator': False,
    }
    if exe_path.is_symlink() or not exe_path.is_file():
        return result
    try:
        size = exe_path.stat().st_size
        if size <= 0 or size > 256 * 1024 * 1024:
            return result
        data = exe_path.read_bytes()
    except OSError:
        return result
    exe_hash = hashlib.sha256(data).hexdigest()
    result['sha256'] = exe_hash
    if exe_hash == SUPPORTED_HOOK_GAME_SHA256:
        result['overlay_supported'] = True
        result['native_menu_supported'] = True
        result['tick_events_supported'] = True
        result['input_api_supported'] = True
        result['cursor_mode_supported'] = True
        result['world_api_supported'] = True
        result['camera_api_supported'] = True
        result['map_api_supported'] = True
        result['native_hud_api_supported'] = True
        result['method'] = 'verified-hash'
        result['resource_open_rva'] = VERIFIED_RESOURCE_OPEN_RVA
        result['sim_step_rva'] = VERIFIED_SIM_STEP_RVA
        result['input_hook_rva'] = VERIFIED_INPUT_ACTIVE_RVA
        result['has_iat_allocator'] = True
        return result

    parsed = _parse_pe64(data)
    if parsed is None:
        return result
    sections, import_rva, _import_size = parsed
    imports = _pe64_imported_names(data, sections, import_rva)
    has_allocator = 'malloc' in imports and 'free' in imports
    result['has_iat_allocator'] = has_allocator
    if not has_allocator:
        return result

    text_section = next((sec for sec in sections if sec[0] == '.text'), None)
    if text_section is None:
        return result
    _name, text_va, _text_vs, text_raw, text_rs = text_section
    if text_raw + text_rs > len(data):
        return result

    text_bytes = data[text_raw:text_raw + text_rs]
    pattern = parse_aob_pattern(RESOURCE_OPEN_AOB)
    offset, count = scan_unique_aob(text_bytes, pattern)
    if count == 1 and offset is not None:
        result['overlay_supported'] = True
        result['native_menu_supported'] = False
        result['method'] = 'aob-scan'
        result['resource_open_rva'] = text_va + offset

        sim_off, sim_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(SIM_STEP_AOB))
        site_off, site_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(SIM_STEP_CALLSITE_AOB))
        if sim_cnt == 1 and sim_off is not None and site_cnt == 1 and site_off is not None:
            result['tick_events_supported'] = True
            result['sim_step_rva'] = text_va + sim_off

        eval_off, eval_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(INPUT_EVAL_SLOT_AOB))
        act_off, act_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(INPUT_ACTIVE_CHECK_AOB))
        frm_off, frm_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(INPUT_FRAME_CALLSITE_AOB))
        if (eval_cnt == 1 and eval_off is not None
                and act_cnt == 1 and act_off is not None
                and frm_cnt == 1 and frm_off is not None):
            result['input_api_supported'] = True
            result['input_hook_rva'] = text_va + act_off

        grab_off, grab_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(MOUSE_GRAB_GATE_AOB))
        focus_off, focus_cnt = scan_unique_aob(text_bytes, parse_aob_pattern(MOUSE_FOCUS_GATE_AOB))
        if grab_cnt == 1 and grab_off is not None and focus_cnt == 1 and focus_off is not None:
            result['cursor_mode_supported'] = True

        _, render_count = scan_unique_aob(text_bytes, parse_aob_pattern(IMGUI_RENDER_AOB))
        if result['tick_events_supported'] and render_count == 1:
            height, _ = scan_unique_aob(text_bytes, parse_aob_pattern(HEIGHT_AT_GRID_AOB))
            if height is not None and height + 112 <= len(text_bytes):
                result['world_api_supported'] = (
                    text_bytes[height + 68:height + 70] == bytes.fromhex('39 91')
                    and text_bytes[height + 82:height + 85] == bytes.fromhex('48 8B 81')
                    and text_bytes[height + 104:height + 108] == bytes.fromhex('C5 FA 10 81')
                )

            camera, _ = scan_unique_aob(text_bytes, parse_aob_pattern(CAMERA_DUMP_AOB))
            if camera is not None and camera + 0x7A <= len(text_bytes):
                yaw = struct.unpack_from('<I', text_bytes, camera + 4)[0]
                pitch = struct.unpack_from('<I', text_bytes, camera + 37)[0]
                result['camera_api_supported'] = yaw >= 0x20 and pitch == yaw + 4
        # Map bounds and native ImGui drawing helpers need the verified executable hash.
    return result
