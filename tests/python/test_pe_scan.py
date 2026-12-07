import hashlib
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from loader.pe_scan import (
    CAMERA_DUMP_AOB,
    FULL_GAME_RESOURCE_OPEN_AOB,
    FULL_SIM_STEP_27184849_AOB,
    FULL_SIM_STEP_AOB,
    FULL_SIM_STEP_CALLSITE_27184849_AOB,
    FULL_SIM_STEP_CALLSITE_AOB,
    HEIGHT_AT_GRID_AOB,
    IMGUI_RENDER_AOB,
    INPUT_ACTIVE_CHECK_AOB,
    INPUT_EVAL_SLOT_AOB,
    INPUT_FRAME_CALLSITE_AOB,
    LOOK_SYNC_AOB,
    MOUSE_FOCUS_GATE_AOB,
    MOUSE_GRAB_GATE_AOB,
    RESOURCE_OPEN_AOB,
    SIM_STEP_AOB,
    SIM_STEP_CALLSITE_AOB,
    parse_aob_pattern,
    probe_game_executable,
    scan_unique_aob,
)


def _build_synthetic_pe64(text_bytes: bytes, imported_functions: tuple[str, ...] = ('malloc', 'free')) -> bytes:
    """Build a minimal valid PE64 image with a .text section and an .idata import table."""
    dos_header = bytearray(0x80)
    dos_header[0:2] = b'MZ'
    struct.pack_into('<I', dos_header, 0x3C, 0x80)

    pe_sig = b'PE\x00\x00'
    # File header: AMD64, 2 sections, optional header size = 240
    file_hdr = struct.pack('<HHIIIHH', 0x8664, 2, 0, 0, 0, 240, 0x22)

    text_va = 0x1000
    text_raw = 0x400
    text_padded = text_bytes + b'\x90' * ((0x200 - (len(text_bytes) % 0x200)) % 0x200 or 0x200)
    text_rsize = len(text_padded)

    idata_va = 0x1000 + ((text_rsize + 0xFFF) & ~0xFFF)
    idata_raw = text_raw + text_rsize

    # Build .idata: [2 descriptors (40 B)] [ILT] [IAT] [DLL name + ImportByName entries]
    idata = bytearray(0x400)
    ilt_off = 0x40
    iat_off = 0x80
    str_cursor = 0xC0
    dll_rva = idata_va + str_cursor
    dll_name = b'api-ms-win-crt-heap-l1-1-0.dll\x00'
    idata[str_cursor:str_cursor + len(dll_name)] = dll_name
    str_cursor += len(dll_name)

    if imported_functions:
        struct.pack_into('<IIIII', idata, 0, idata_va + ilt_off, 0, 0, dll_rva, idata_va + iat_off)
        for idx, fn in enumerate(imported_functions):
            hint_rva = idata_va + str_cursor
            entry = b'\x00\x00' + fn.encode('ascii') + b'\x00'
            idata[str_cursor:str_cursor + len(entry)] = entry
            str_cursor += len(entry) + (len(entry) % 2)
            struct.pack_into('<Q', idata, ilt_off + idx * 8, hint_rva)
            struct.pack_into('<Q', idata, iat_off + idx * 8, hint_rva)

    opt_hdr = bytearray(240)
    struct.pack_into('<H', opt_hdr, 0, 0x20B)  # PE32+
    struct.pack_into('<I', opt_hdr, 108, 16)   # NumberOfRvaAndSizes
    if imported_functions:
        struct.pack_into('<II', opt_hdr, 120, idata_va, len(idata))  # DataDirectory[1] Import

    sec_text = struct.pack('<8sIIIIIIHHI', b'.text\x00\x00\x00', len(text_bytes), text_va, text_rsize, text_raw, 0, 0, 0, 0, 0x60000020)
    sec_idata = struct.pack('<8sIIIIIIHHI', b'.idata\x00\x00', len(idata), idata_va, len(idata), idata_raw, 0, 0, 0, 0, 0x40000040)

    headers = bytes(dos_header) + pe_sig + file_hdr + bytes(opt_hdr) + sec_text + sec_idata
    headers += b'\x00' * (text_raw - len(headers))
    return headers + text_padded + bytes(idata)


def _materialize_pattern(pattern_text: str, fill_byte: int = 0xAA) -> bytes:
    return bytes(fill_byte if b is None else b for b in parse_aob_pattern(pattern_text))


class PeScanTests(unittest.TestCase):
    def test_scan_unique_aob_handles_zero_one_and_ambiguous_matches(self):
        pat = parse_aob_pattern('41 57 ?? 89 ?? C3')
        self.assertEqual(scan_unique_aob(b'\x90' * 32, pat), (None, 0))
        one = b'\x90\x90\x41\x57\x12\x89\x34\xC3\x90'
        self.assertEqual(scan_unique_aob(one, pat), (2, 1))
        two = one + one
        self.assertEqual(scan_unique_aob(two, pat), (None, 2))

    def test_probe_game_executable_detects_aob_plus_iat_on_new_build(self):
        sample = _materialize_pattern(RESOURCE_OPEN_AOB, fill_byte=0x55)
        pe_bytes = _build_synthetic_pe64(b'\x90' * 0x30 + sample + b'\xCC' * 16)
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            exe.write_bytes(pe_bytes)
            info = probe_game_executable(exe)
            self.assertTrue(info['overlay_supported'])
            self.assertFalse(info['native_menu_supported'])
            self.assertEqual(info['method'], 'aob-scan')
            self.assertEqual(info['resource_open_rva'], 0x1030)
            self.assertTrue(info['has_iat_allocator'])

    def test_probe_game_executable_fails_closed_when_ambiguous_or_missing_iat(self):
        sample = _materialize_pattern(RESOURCE_OPEN_AOB, fill_byte=0x11)
        with tempfile.TemporaryDirectory() as tmp:
            ambiguous = Path(tmp) / 'ambiguous.exe'
            ambiguous.write_bytes(_build_synthetic_pe64(sample + b'\x90\x90' + sample))
            self.assertFalse(probe_game_executable(ambiguous)['overlay_supported'])

            no_iat = Path(tmp) / 'no_iat.exe'
            no_iat.write_bytes(_build_synthetic_pe64(sample, imported_functions=('malloc',)))
            info = probe_game_executable(no_iat)
            self.assertFalse(info['overlay_supported'])
            self.assertFalse(info['has_iat_allocator'])

    def test_full_game_requires_matching_hash_unique_signature_and_allocator(self):
        sample = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for label, text, imports, known, expected in (
                ('known', sample, ('malloc', 'free'), True, True),
                ('unknown', sample, ('malloc', 'free'), False, False),
                ('ambiguous', sample + sample, ('malloc', 'free'), True, False),
                ('missing allocator', sample, ('malloc',), True, False),
            ):
                with self.subTest(label=label):
                    image = _build_synthetic_pe64(text, imports)
                    exe.write_bytes(image)
                    if known:
                        with patch('loader.pe_scan.FULL_GAME_27140130_SHA256', hashlib.sha256(image).hexdigest()):
                            info = probe_game_executable(exe)
                    else:
                        info = probe_game_executable(exe)
                    self.assertEqual(info['overlay_supported'], expected)
                    self.assertEqual(info['native_menu_supported'], expected)
                    self.assertEqual(info['resource_open_rva'], 0x1000 if expected else None)

    def test_full_game_environment_probe_requires_tick_and_verified_look_signature(self):
        resource = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        look = _materialize_pattern(LOOK_SYNC_AOB)
        step = _materialize_pattern(FULL_SIM_STEP_AOB)
        callsite = bytearray(_materialize_pattern(FULL_SIM_STEP_CALLSITE_AOB))
        site_offset = len(resource) + len(step) + len(look)
        struct.pack_into('<i', callsite, 17, len(resource) - (site_offset + 21))
        struct.pack_into('<i', callsite, 86, len(callsite) - 90)
        look_offset = len(resource) + len(step)

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for label, suffix, look_rva, expected in (
                ('verified', b'', 0x1000 + look_offset, True),
                ('wrong RVA', b'', 0x1000 + look_offset + 1, False),
                ('ambiguous', look, 0x1000 + look_offset, False),
            ):
                with self.subTest(label=label):
                    image = _build_synthetic_pe64(resource + step + look + callsite + struct.pack('<f', 1 / 60) + suffix)
                    exe.write_bytes(image)
                    with patch('loader.pe_scan.FULL_GAME_27140130_SHA256', hashlib.sha256(image).hexdigest()), \
                         patch('loader.pe_scan.FULL_LOOK_SYNC_RVA', look_rva):
                        info = probe_game_executable(exe)
                    self.assertTrue(info['tick_events_supported'])
                    self.assertEqual(info['env_control_supported'], expected)

    def test_full_game_ship_catalog_requires_verified_call_target(self):
        resource = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        step = _materialize_pattern(FULL_SIM_STEP_AOB)
        callsite = bytearray(_materialize_pattern(FULL_SIM_STEP_CALLSITE_AOB))
        site_offset = len(resource) + len(step)
        struct.pack_into('<i', callsite, 17, len(resource) - (site_offset + 21))
        struct.pack_into('<i', callsite, 86, len(callsite) - 90)
        text = bytearray(resource + step + callsite + struct.pack('<f', 1 / 60))
        target_rva = 0x1000
        ship_call_rva = 0x1000 + len(text)
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for delta in (0, 1):
                with self.subTest(target_delta=delta):
                    image = _build_synthetic_pe64(
                        text + b'\xE8' + struct.pack('<i', target_rva + delta - ship_call_rva - 5)
                    )
                    exe.write_bytes(image)
                    with patch('loader.pe_scan.FULL_GAME_27140130_SHA256', hashlib.sha256(image).hexdigest()), \
                         patch('loader.pe_scan.FULL_SHIP_CLASS_CALL_RVA', ship_call_rva), \
                         patch('loader.pe_scan.FULL_SHIP_CLASS_RVA', target_rva):
                        info = probe_game_executable(exe)
                    self.assertTrue(info['game_session_supported'])
                    self.assertEqual(info['vehicle_spawn_catalog_supported'], delta == 0)

    def test_full_game_vehicle_placement_requires_world_and_all_verified_calls(self):
        resource = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        step = _materialize_pattern(FULL_SIM_STEP_AOB)
        callsite = bytearray(_materialize_pattern(FULL_SIM_STEP_CALLSITE_AOB))
        site_offset = len(resource) + len(step)
        struct.pack_into('<i', callsite, 17, len(resource) - (site_offset + 21))
        struct.pack_into('<i', callsite, 86, len(callsite) - 90)
        render = _materialize_pattern(IMGUI_RENDER_AOB)
        height = bytearray(_materialize_pattern(HEIGHT_AT_GRID_AOB).ljust(112, b'\x90'))
        height[68:70] = bytes.fromhex('39 91')
        height[82:85] = bytes.fromhex('48 8B 81')
        height[104:108] = bytes.fromhex('C5 FA 10 81')
        section_rva = 0x1000
        prefix = resource + step + callsite + struct.pack('<f', 1 / 60) + render + height
        sites = (0x1600, 0x1610, 0x1620)
        targets = (0x1650, 0x1660, 0x1670)
        calls = tuple(zip(sites, targets))

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for case in ('valid', 'wrong target', 'wrong opcode', 'no tick', 'no world', 'unknown build'):
                with self.subTest(case=case):
                    text = bytearray(prefix.ljust(0x700, b'\x90'))
                    for site, target in calls:
                        struct.pack_into('<Bi', text, site - section_rva, 0xE8, target - site - 5)
                    if case == 'wrong target':
                        struct.pack_into('<i', text, sites[2] - section_rva + 1,
                                         targets[2] - sites[2] - 4)
                    elif case == 'wrong opcode':
                        text[sites[1] - section_rva] = 0xE9
                    elif case == 'no tick':
                        text[len(resource)] ^= 1
                    elif case == 'no world':
                        text[len(resource) + len(step) + len(callsite) + 4] ^= 1
                    image = _build_synthetic_pe64(text)
                    exe.write_bytes(image)
                    full_hash = hashlib.sha256(image).hexdigest() if case != 'unknown build' else '0' * 64
                    with patch('loader.pe_scan.FULL_GAME_27140130_SHA256', full_hash), \
                         patch('loader.pe_scan.FULL_VEHICLE_PLACEMENT_CALLS', calls):
                        info = probe_game_executable(exe)
                    self.assertEqual(info['vehicle_placement_supported'], case == 'valid')

    def test_full_game_model_paint_checks_live_and_profile_calls_separately(self):
        resource = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        step = _materialize_pattern(FULL_SIM_STEP_AOB)
        callsite = bytearray(_materialize_pattern(FULL_SIM_STEP_CALLSITE_AOB))
        site_offset = len(resource) + len(step)
        struct.pack_into('<i', callsite, 17, len(resource) - (site_offset + 21))
        struct.pack_into('<i', callsite, 86, len(callsite) - 90)
        render = _materialize_pattern(IMGUI_RENDER_AOB)
        height = bytearray(_materialize_pattern(HEIGHT_AT_GRID_AOB).ljust(112, b'\x90'))
        height[68:70] = bytes.fromhex('39 91')
        height[82:85] = bytes.fromhex('48 8B 81')
        height[104:108] = bytes.fromhex('C5 FA 10 81')
        section_rva = 0x1000
        prefix = resource + step + callsite + struct.pack('<f', 1 / 60) + render + height
        calls = ((0x1600, 0x1650), (0x1610, 0x1660))
        profile_calls = ((0x1620, 0x1650), (0x1630, 0x1670))

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            profile_failures = ('profile first target', 'profile second target', 'profile wrong opcode')
            cases = ('valid', 'first target', 'second target', 'wrong opcode',
                     'no tick', 'no world', 'unknown build', *profile_failures)
            for case in cases:
                with self.subTest(case=case):
                    text = bytearray(prefix.ljust(0x700, b'\x90'))
                    for site, target in (*calls, *profile_calls):
                        struct.pack_into('<Bi', text, site - section_rva, 0xE8, target - site - 5)
                    if case.endswith('target'):
                        tested_calls = profile_calls if case.startswith('profile') else calls
                        site, target = tested_calls[0 if 'first' in case else 1]
                        struct.pack_into('<i', text, site - section_rva + 1, target - site - 4)
                    elif case.endswith('wrong opcode'):
                        tested_calls = profile_calls if case.startswith('profile') else calls
                        text[tested_calls[0][0] - section_rva] = 0xE9
                    elif case == 'no tick':
                        text[len(resource)] ^= 1
                    elif case == 'no world':
                        text[len(resource) + len(step) + len(callsite) + 4] ^= 1
                    image = _build_synthetic_pe64(text)
                    exe.write_bytes(image)
                    full_hash = hashlib.sha256(image).hexdigest() if case != 'unknown build' else '0' * 64
                    with patch('loader.pe_scan.FULL_GAME_27140130_SHA256', full_hash), \
                         patch('loader.pe_scan.FULL_VEHICLE_MODEL_PAINT_CALLS', calls), \
                         patch('loader.pe_scan.FULL_VEHICLE_MODEL_PAINT_PROFILE_CALLS', profile_calls):
                        info = probe_game_executable(exe)
                    self.assertEqual(info['vehicle_model_paint_supported'], case in ('valid', *profile_failures))
                    self.assertEqual(info['vehicle_model_paint_profile_supported'], case == 'valid')

    def test_full_game_input_requires_both_verified_calls(self):
        resource = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        section_rva = 0x1000
        axis_rva, wrapper_rva = 0x1040, 0x1060
        wrapper_call_rva, gameplay_call_rva = 0x106E, 0x1090
        event_rva, event_calls = 0x10A0, (0x10B0, 0x10C0)
        desc_rva = 0x1200
        text = bytearray(resource.ljust(0x2000, b'\x90'))

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for gameplay_target, wrapper_target, event_target, expected in (
                (wrapper_rva, axis_rva, event_rva, True),
                (wrapper_rva, axis_rva, event_rva + 1, True),
                (wrapper_rva + 1, axis_rva, event_rva, False),
                (wrapper_rva, axis_rva + 1, event_rva, False),
            ):
                with self.subTest(gameplay_target=gameplay_target, wrapper_target=wrapper_target, event_target=event_target):
                    for location, target in ((gameplay_call_rva, gameplay_target),
                                             (wrapper_call_rva, wrapper_target),
                                             (event_calls[0], event_rva), (event_calls[1], event_target)):
                        struct.pack_into('<Bi', text, location - section_rva, 0xE8, target - location - 5)
                    image = _build_synthetic_pe64(text)
                    exe.write_bytes(image)
                    with patch.multiple(
                        'loader.pe_scan',
                        FULL_GAME_27140130_SHA256=hashlib.sha256(image).hexdigest(),
                        FULL_ACTION_PRESSED_RVA=wrapper_rva,
                        FULL_ACTION_AXIS_RVA=axis_rva,
                        FULL_ACTION_PRESSED_AXIS_CALL_RVA=wrapper_call_rva,
                        FULL_GAMEPLAY_INPUT_CALL_RVA=gameplay_call_rva,
                        FULL_ACTION_EVENT_RVA=event_rva,
                        FULL_ACTION_EVENT_CALLS=event_calls,
                        FULL_ACTION_TABLE_RVA=desc_rva,
                    ):
                        info = probe_game_executable(exe)
                    self.assertEqual(info['input_api_supported'], expected)
                    self.assertEqual(info['input_action_events_supported'], expected and event_target == event_rva)
                    self.assertEqual(info['input_hook_rva'], axis_rva if expected else None)

    def test_probe_game_executable_detects_tick_and_input_aob_independently(self):
        res = _materialize_pattern(RESOURCE_OPEN_AOB, fill_byte=0x55)
        sim = _materialize_pattern(SIM_STEP_AOB, fill_byte=0x44)
        sim_site = _materialize_pattern(SIM_STEP_CALLSITE_AOB, fill_byte=0x33)
        in_eval = _materialize_pattern(INPUT_EVAL_SLOT_AOB, fill_byte=0x22)
        in_act = _materialize_pattern(INPUT_ACTIVE_CHECK_AOB, fill_byte=0x11)
        in_site = _materialize_pattern(INPUT_FRAME_CALLSITE_AOB, fill_byte=0x66)
        mouse_grab = _materialize_pattern(MOUSE_GRAB_GATE_AOB, fill_byte=0x77)
        mouse_focus = _materialize_pattern(MOUSE_FOCUS_GATE_AOB, fill_byte=0x88)

        with tempfile.TemporaryDirectory() as tmp:
            # Overlay only -> tick_events, input_api, and cursor_mode degrade cleanly to False.
            base_only = Path(tmp) / 'overlay_only.exe'
            base_only.write_bytes(_build_synthetic_pe64(b'\x90' * 16 + res + b'\xCC' * 16))
            info_base = probe_game_executable(base_only)
            self.assertTrue(info_base['overlay_supported'])
            self.assertFalse(info_base['tick_events_supported'])
            self.assertFalse(info_base['input_api_supported'])
            self.assertFalse(info_base['cursor_mode_supported'])

            # All patterns present uniquely -> tick_events, input_api, and cursor_mode active.
            full_text = (
                b'\x90' * 16 + res + b'\xCC' * 16
                + sim + b'\xCC' * 16 + sim_site + b'\xCC' * 16
                + in_eval + b'\xCC' * 16 + in_act + b'\xCC' * 16 + in_site + b'\xCC' * 16
                + mouse_grab + b'\xCC' * 16 + mouse_focus + b'\xCC' * 16
            )
            full_exe = Path(tmp) / 'full.exe'
            full_exe.write_bytes(_build_synthetic_pe64(full_text))
            info_full = probe_game_executable(full_exe)
            self.assertTrue(info_full['overlay_supported'])
            self.assertTrue(info_full['tick_events_supported'])
            self.assertTrue(info_full['input_api_supported'])
            self.assertTrue(info_full['cursor_mode_supported'])
            self.assertIsNotNone(info_full['sim_step_rva'])
            self.assertIsNotNone(info_full['input_hook_rva'])

    def test_world_and_camera_need_render_hook_and_independent_layouts(self):
        core = b'\x90'.join(_materialize_pattern(pattern) for pattern in (
            RESOURCE_OPEN_AOB, SIM_STEP_AOB, SIM_STEP_CALLSITE_AOB,
        ))
        render = _materialize_pattern(IMGUI_RENDER_AOB)
        height = bytearray(_materialize_pattern(HEIGHT_AT_GRID_AOB).ljust(112, b'\x90'))
        height[68:70] = bytes.fromhex('39 91')
        height[82:85] = bytes.fromhex('48 8B 81')
        height[104:108] = bytes.fromhex('C5 FA 10 81')
        camera = bytearray(_materialize_pattern(CAMERA_DUMP_AOB).ljust(0x7A, b'\x90'))
        struct.pack_into('<I', camera, 4, 0x19EE0)
        struct.pack_into('<I', camera, 37, 0x19EE4)

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for name, sections, world, cam in (
                ('no render', (core, height, camera), False, False),
                ('unique layouts', (core, render, height, camera), True, True),
                ('ambiguous terrain', (core, render, height, height, camera), False, True),
            ):
                with self.subTest(name=name):
                    exe.write_bytes(_build_synthetic_pe64(b'\x90' * 16 + (b'\xCC' * 16).join(sections)))
                    info = probe_game_executable(exe)
                    self.assertTrue(info['overlay_supported'])
                    self.assertEqual(info['world_api_supported'], world)
                    self.assertEqual(info['camera_api_supported'], cam)
                    self.assertFalse(info['map_api_supported'])
                    self.assertFalse(info['native_hud_api_supported'])

    def test_full_game_27184849_top_speed_requires_verified_calls_and_fails_closed_on_27140130(self):
        resource = _materialize_pattern(FULL_GAME_RESOURCE_OPEN_AOB)
        step = _materialize_pattern(FULL_SIM_STEP_27184849_AOB)
        callsite = bytearray(_materialize_pattern(FULL_SIM_STEP_CALLSITE_27184849_AOB))
        site_offset = len(resource) + len(step)
        struct.pack_into('<i', callsite, 17, len(resource) - (site_offset + 21))
        struct.pack_into('<i', callsite, 86, len(callsite) - 90)
        render = _materialize_pattern(IMGUI_RENDER_AOB)
        height = bytearray(_materialize_pattern(HEIGHT_AT_GRID_AOB).ljust(112, b'\x90'))
        height[68:70] = bytes.fromhex('39 91')
        height[82:85] = bytes.fromhex('48 8B 81')
        height[104:108] = bytes.fromhex('C5 FA 10 81')
        section_rva = 0x1000
        prefix = resource + step + callsite + struct.pack('<f', 1 / 60) + render + height
        getters = (0x1650, 0x1660, 0x1670)
        getter_calls = (0x1600, 0x1610)
        top_speed_calls = (0x1620, 0x1630, 0x1640)

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'dirttown.exe'
            for case in ('valid_27184849', 'bad_top_speed_call', 'missing_getters', 'build_27140130'):
                with self.subTest(case=case):
                    text = bytearray(prefix.ljust(0x700, b'\x90'))
                    if case != 'missing_getters':
                        for site in getter_calls:
                            text[site - section_rva:site - section_rva + 3] = bytes.fromhex('FF 50 28')
                    for site in top_speed_calls:
                        text[site - section_rva:site - section_rva + 3] = bytes.fromhex('FF 50 28')
                    if case == 'bad_top_speed_call':
                        text[top_speed_calls[1] - section_rva + 2] = 0x30
                    image = _build_synthetic_pe64(text)
                    exe.write_bytes(image)
                    img_hash = hashlib.sha256(image).hexdigest()
                    if case == 'build_27140130':
                        with patch('loader.pe_scan.FULL_GAME_27140130_SHA256', img_hash):
                            info = probe_game_executable(exe)
                        self.assertFalse(info['vehicle_top_speed_supported'])
                    else:
                        with patch('loader.pe_scan.FULL_GAME_27184849_SHA256', img_hash), \
                             patch('loader.pe_scan.FULL_WHEEL_DRIVE_27184849_GETTERS', getters), \
                             patch('loader.pe_scan.FULL_WHEEL_DRIVE_27184849_GETTER_CALLS', getter_calls), \
                             patch('loader.pe_scan.FULL_TRACTION_DRIVE_27184849_GETTERS', ()), \
                             patch('loader.pe_scan.FULL_TRACTION_DRIVE_27184849_GETTER_CALLS', ()), \
                             patch('loader.pe_scan.FULL_TOP_SPEED_27184849_CALLS', top_speed_calls):
                            info = probe_game_executable(exe)
                        self.assertEqual(info['vehicle_top_speed_supported'], case == 'valid_27184849')


if __name__ == '__main__':
    unittest.main()
