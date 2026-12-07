"""Offline PE64 AOB signature and IAT compatibility probe for dirttown.exe."""
from __future__ import annotations

import hashlib
import struct
from pathlib import Path

from .config import (
    FULL_GAME_27140130_SHA256,
    FULL_GAME_27184849_SHA256,
    SUPPORTED_HOOK_GAME_SHA256,
)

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

# Full Steam build 27140130. Keep in sync with scanner.cpp.
FULL_GAME_RESOURCE_OPEN_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 '
    '48 81 EC 28 04 00 00 '
    '48 8D BC 24 80 00 00 00 49 89 CC 48 8D 74 24 70 48 89 D3 '
    '48 89 7C 24 70 C6 84 24 80 00 00 00 00 '
    '48 C7 44 24 78 00 00 00 00 E8 ?? ?? ?? ?? '
    '48 85 C0 74 ?? 49 8B 54 24 08 49 8B 0C 24 49 89 F0 '
    'E8 ?? ?? ?? ?? 84 C0 74 ??'
)

FULL_SIM_STEP_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 06 00 00 '
    'C5 F8 11 B4 24 F0 05 00 00 C5 F8 11 BC 24 00 06 00 00 C5 78 11 84 24 10 06 00 00 '
    'C5 78 11 8C 24 20 06 00 00 C5 78 11 94 24 30 06 00 00 C5 78 11 9C 24 40 06 00 00 '
    'C5 78 11 A4 24 50 06 00 00 C5 78 11 AC 24 60 06 00 00 C5 78 11 B4 24 70 06 00 00 '
    'C5 78 11 BC 24 80 06 00 00 48 8D 84 24 5F 05 00 00 48 89 CB 48 83 E0 E0 48 89 C6'
)
FULL_SIM_STEP_CALLSITE_AOB = (
    'E8 ?? ?? ?? ?? 4C 89 F1 48 89 84 24 B0 0A 00 00 E8 ?? ?? ?? ?? '
    'E8 ?? ?? ?? ?? 48 2B 84 24 B0 0A 00 00 78 ?? C4 E1 AB 2A C0 '
    'C4 C2 A1 AB 86 A0 65 01 00 C5 FB 58 84 24 60 20 00 00 C5 FB 11 84 24 60 20 00 00 '
    'E8 ?? ?? ?? ?? C5 FB 10 8C 24 00 1E 00 00 C5 AA 5A 05 ?? ?? ?? ??'
)

VERIFIED_RESOURCE_OPEN_RVA = 0x00D1B030
FULL_HUD_MINIMAP_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 58 02 00 00 C5 F8 11 B4 24 B0 01 00 00 C5 F8 11 BC 24 C0 01 00 00 '
    'C5 78 11 84 24 D0 01 00 00 C5 78 11 8C 24 E0 01 00 00 C5 78 11 94 24 F0 01 00 00 '
    'C5 78 11 9C 24 00 02 00 00 C5 78 11 A4 24 10 02 00 00 C5 78 11 AC 24 20 02 00 00 '
    'C5 78 11 B4 24 30 02 00 00 C5 78 11 BC 24 40 02 00 00 C5 C0 57 FF 48 89 CE 44 89 CD 49 89 D5 4C 89 C3'
)
FULL_HUD_SEAT_AOB = '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC B8 06 00 00 C5 F8 11 B4 24 40 06 00 00 C5 F8 11 BC 24 50 06 00 00'
FULL_CAMERA_DUMP_AOB = 'C4 41 7A 10 AE C0 43 03 00 48 8D 8C 24 30 09 00 00 C4 41 7A 10 A6 C4 43 03 00 C5 78 11 E9 C5 78 11 E2 E8 ?? ?? ?? ?? 41 8B 86 E0 3E 03 00'
FULL_MOUSE_FOCUS_AOB = '48 8B 8C 24 F8 F5 04 00 E8 ?? ?? ?? ?? 48 C1 E8 09 48 89 C3 83 E3 01 E9 ?? ?? ?? ??'
FULL_MOUSE_GRAB_AOB = '3A 9C 24 A0 00 00 00 74 ?? 48 8B 8C 24 F8 F5 04 00 0F B6 D3 E8 ?? ?? ?? ?? 88 9C 24 A0 00 00 00'
# Match kLookSyncAobPattern and the verified full-build RVA used by the hook.
LOOK_SYNC_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 04 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? 48 89 CB 4C'
)
FULL_LOOK_SYNC_RVA = 0x009DA780
FULL_PLAYER_TELEPORT_CALLS = (
    (0x00C7E7FA, 0x00C7BA00),
    (0x00C7D62F, 0x00C7CC80),
    (0x00C8DD23, 0x00E83030),
    (0x00C7E827, 0x01ACC560),
    (0x00E830B9, 0x00E81E90),
    (0x00C747AC, 0x00E81E90),
)
# Verified full-build native paths used by placement, exact-slot removal, and
# the game's local delivery-owner assignment.
FULL_VEHICLE_PLACEMENT_CALLS = (
    (0x00ADEB96, 0x00FD5920),
    (0x00FDD689, 0x00FD96A0),
    (0x00FE0681, 0x00FC2A20),
)
FULL_VEHICLE_MODEL_PAINT_CALLS = (
    (0x00CD03CC, 0x00C46430),
    (0x00CD03FD, 0x00C45F90),
)
FULL_VEHICLE_MODEL_PAINT_PROFILE_CALLS = (
    (0x00CCFB72, 0x00C46430),
    (0x0079E63E, 0x009D3290),
)
FULL_ACTION_PRESSED_RVA = 0x0000B310
FULL_ACTION_AXIS_RVA = 0x000096E0
FULL_ACTION_PRESSED_AXIS_CALL_RVA = 0x0000B33E
FULL_GAMEPLAY_INPUT_CALL_RVA = 0x007962BA
FULL_ACTION_EVENT_RVA = 0x0000A3F0
FULL_ACTION_EVENT_CALLS = (0x007A3227, 0x007A346B)
FULL_ACTION_TABLE_RVA = 0x01AF72C0
FULL_ACTION_TABLE_BYTES = 102 * 0x48
FULL_WHEEL_DRIVE_GETTERS = (0x0198A060, 0x019908B0, 0x01992990)
FULL_WHEEL_DRIVE_GETTER_CALLS = (0x00289836, 0x00289F75)
FULL_TRACTION_DRIVE_GETTERS = (0x0198CAE0, 0x0198D7F0, 0x019914A0, 0x01993A00)
FULL_TRACTION_DRIVE_GETTER_CALLS = (0x0029D190, 0x0029D251)
VERIFIED_SIM_STEP_RVA = 0x00BA9A70
FULL_SHIP_CLASS_CALL_RVA = 0x00FBF1C8
FULL_SHIP_CLASS_RVA = 0x00C77D60
VERIFIED_INPUT_ACTIVE_RVA = 0x0029AC30

# Full Steam build 27184849 (App ID 5275590). Keep in sync with scanner.cpp and C++ hook profiles.
FULL_SIM_STEP_27184849_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC A8 06 00 00 '
    'C5 F8 11 B4 24 00 06 00 00 C5 F8 11 BC 24 10 06 00 00 C5 78 11 84 24 20 06 00 00 '
    'C5 78 11 8C 24 30 06 00 00 C5 78 11 94 24 40 06 00 00 C5 78 11 9C 24 50 06 00 00 '
    'C5 78 11 A4 24 60 06 00 00 C5 78 11 AC 24 70 06 00 00 C5 78 11 B4 24 80 06 00 00 '
    'C5 78 11 BC 24 90 06 00 00 48 8D 84'
)
FULL_SIM_STEP_CALLSITE_27184849_AOB = (
    'E8 ?? ?? ?? ?? 48 89 D9 48 89 84 24 08 0B 00 00 E8 ?? ?? ?? ?? '
    'E8 ?? ?? ?? ?? 48 2B 84 24 08 0B 00 00 78 ?? C4 E1 C3 2A C0 '
    'C4 E2 B9 AB 83 20 6B 01 00 C5 FB 58 84 24 C0 21 00 00 C5 FB 11 84 24 C0 21 00 00 '
    'E8 ?? ?? ?? ?? C5 FB 10 8C 24 60 1F 00 00 C5 C2 5A 05 ?? ?? ?? ??'
)
FULL_HUD_SEAT_27184849_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC C8 06 00 00 '
    'C5 F8 11 B4 24 50 06 00 00 C5 F8 11 BC 24 60 06 00 00'
)
FULL_CAMERA_DUMP_27184849_AOB = (
    'C5 7A 10 AB A0 4A 03 00 C5 7A 10 A3 A4 4A 03 00 48 8D 8C 24 80 09 00 00 '
    'C5 78 11 E2 C5 78 11 E9 E8 ?? ?? ?? ?? 8B 83 C0 45 03 00'
)
FULL_MOUSE_FOCUS_27184849_AOB = (
    '48 8B 8C 24 68 F8 04 00 E8 ?? ?? ?? ?? 48 C1 E8 09 48 89 C6 83 E6 01 E9 ?? ?? ?? ??'
)
FULL_MOUSE_GRAB_27184849_AOB = (
    '40 3A B4 24 00 01 00 00 74 ?? 48 8B 8C 24 68 F8 04 00 '
    '40 0F B6 D6 E8 ?? ?? ?? ?? 40 88 B4 24 00 01 00 00'
)
FULL_LOOK_SYNC_27184849_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC A8 04 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? 48 89 CB 4C'
)
FULL_LOOK_SYNC_27184849_RVA = 0x00A162E0
FULL_PLAYER_TELEPORT_27184849_CALLS = (
    (0x00CC893A, 0x00CC5B40),
    (0x00CC776F, 0x00CC6DC0),
    (0x00CD89A3, 0x00ED9010),
    (0x00CC8967, 0x01B43BE0),
    (0x00ED81E7, 0x00ED44C0),
    (0x01035F96, 0x00ED44C0),
)
FULL_PLAYER_FLY_27184849_CALLS = (
    (0x00ED9099, 0x00ED7E50),
    (0x00CBDB73, 0x002FFFA0),
    (0x00CBE28C, 0x002FFFA0),
)
FULL_VEHICLE_PLACEMENT_27184849_CALLS = (
    (0x00B1DF6E, 0x01031780),
    (0x0103DF44, 0x01035550),
    (0x0103B86A, 0x01029EF0),
)
FULL_VEHICLE_MODEL_PAINT_27184849_CALLS = (
    (0x00D1D49C, 0x00C8E770),
    (0x00D1D4CD, 0x00C8E2D0),
)
FULL_VEHICLE_MODEL_PAINT_PROFILE_27184849_CALLS = (
    (0x00D1CBE2, 0x00C8E770),
    (0x007CC897, 0x00A0E060),
)
FULL_ACTION_PRESSED_27184849_RVA = 0x0000B2D0
FULL_ACTION_AXIS_27184849_RVA = 0x000096A0
FULL_ACTION_PRESSED_AXIS_CALL_27184849_RVA = 0x0000B2FE
FULL_GAMEPLAY_INPUT_CALL_27184849_RVA = 0x007C7382
FULL_ACTION_EVENT_27184849_RVA = 0x0000A3B0
FULL_ACTION_EVENT_27184849_CALLS = (0x007D1D84, 0x007D3AE0)
FULL_ACTION_TABLE_27184849_RVA = 0x01B70520
FULL_ACTION_TABLE_27184849_BYTES = 105 * 0x60
FULL_WHEEL_DRIVE_27184849_GETTERS = (0x019FF600, 0x01A05D90, 0x01A07EB0)
FULL_WHEEL_DRIVE_27184849_GETTER_CALLS = (0x002A5EB6, 0x002A65F5)
FULL_TRACTION_DRIVE_27184849_GETTERS = (0x01A01FC0, 0x01A02CD0, 0x01A069B0, 0x01A08F20)
FULL_TRACTION_DRIVE_27184849_GETTER_CALLS = (0x002B7710, 0x002B77D1)
FULL_TOP_SPEED_27184849_CALLS = (0x002B78FC, 0x002B7A8D, 0x002BA2AE)
FULL_SHIP_CLASS_CALL_27184849_RVA = 0x0101AEA8
FULL_SHIP_CLASS_27184849_RVA = 0x00CC1E40
FULL_SDL_WINDOW_FLAGS_27140130_RVA = 0x0135DDA0
FULL_SDL_WINDOW_FLAGS_27184849_RVA = 0x013D0FA0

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

LOOK_SYNC_AOB = (
    '41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 04 00 00 '
    'C5 F8 11 B4 24 ?? ?? ?? ?? 48 89 CB 4C'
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


def _drive_getter_sites_present(text_bytes, text_va, getters, calls):
    return (
        bool(getters)
        and bool(calls)
        and all(0 <= rva - text_va <= len(text_bytes) - 8 for rva in getters)
        and all(0 <= rva - text_va <= len(text_bytes) - 3
                and text_bytes[rva - text_va:rva - text_va + 3] == b'\xff\x50\x28'
                for rva in calls)
    )


def _direct_calls_present(text_bytes, text_va, calls):
    return all(
        0 <= site - text_va <= len(text_bytes) - 5
        and 0 <= target - text_va < len(text_bytes)
        and text_bytes[site - text_va] == 0xE8
        and site + 5 + struct.unpack_from('<i', text_bytes, site - text_va + 1)[0] == target
        for site, target in calls
    )


def probe_game_executable(exe_path: Path | str) -> dict:
    """Check whether dirttown.exe supports Dynamic Overlay (known hash or unique AOB + IAT)."""
    exe_path = Path(exe_path)
    result = {
        'overlay_supported': False,
        'native_menu_supported': False,
        'tick_events_supported': False,
        'input_api_supported': False,
        'input_action_events_supported': False,
        'vehicle_physics_supported': False,
        'vehicle_traction_supported': False,
        'vehicle_top_speed_supported': False,
        'vehicle_spawn_catalog_supported': False,
        'vehicle_placement_supported': False,
        'vehicle_model_paint_supported': False,
        'vehicle_model_paint_profile_supported': False,
        'game_session_supported': False,
        'cursor_mode_supported': False,
        'world_api_supported': False,
        'player_teleport_supported': False,
        'vehicle_teleport_supported': False,
        'player_fly_supported': False,
        'camera_api_supported': False,
        'map_api_supported': False,
        'native_hud_api_supported': False,
        'env_control_supported': False,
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
        result['env_control_supported'] = True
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
    full_profiles = {
        FULL_GAME_27140130_SHA256: {
            'sim_step_aob': FULL_SIM_STEP_AOB,
            'sim_step_callsite_aob': FULL_SIM_STEP_CALLSITE_AOB,
            'hud_seat_aob': FULL_HUD_SEAT_AOB,
            'camera_dump_aob': FULL_CAMERA_DUMP_AOB,
            'mouse_focus_aob': FULL_MOUSE_FOCUS_AOB,
            'mouse_grab_aob': FULL_MOUSE_GRAB_AOB,
            'sdl_flags_rva': FULL_SDL_WINDOW_FLAGS_27140130_RVA,
            'look_sync_aob': LOOK_SYNC_AOB,
            'look_sync_rva': FULL_LOOK_SYNC_RVA,
            'teleport_calls': FULL_PLAYER_TELEPORT_CALLS,
            'placement_calls': FULL_VEHICLE_PLACEMENT_CALLS,
            'model_paint_calls': FULL_VEHICLE_MODEL_PAINT_CALLS,
            'model_paint_profile_calls': FULL_VEHICLE_MODEL_PAINT_PROFILE_CALLS,
            'action_pressed_rva': FULL_ACTION_PRESSED_RVA,
            'action_axis_rva': FULL_ACTION_AXIS_RVA,
            'action_pressed_axis_call_rva': FULL_ACTION_PRESSED_AXIS_CALL_RVA,
            'gameplay_input_call_rva': FULL_GAMEPLAY_INPUT_CALL_RVA,
            'action_event_rva': FULL_ACTION_EVENT_RVA,
            'action_event_calls': FULL_ACTION_EVENT_CALLS,
            'action_table_rva': FULL_ACTION_TABLE_RVA,
            'action_table_bytes': FULL_ACTION_TABLE_BYTES,
            'wheel_drive_getters': FULL_WHEEL_DRIVE_GETTERS,
            'wheel_drive_calls': FULL_WHEEL_DRIVE_GETTER_CALLS,
            'traction_drive_getters': FULL_TRACTION_DRIVE_GETTERS,
            'traction_drive_calls': FULL_TRACTION_DRIVE_GETTER_CALLS,
            'top_speed_calls': (),
            'fly_calls': (),
            'ship_class_call_rva': FULL_SHIP_CLASS_CALL_RVA,
            'ship_class_rva': FULL_SHIP_CLASS_RVA,
        },
        FULL_GAME_27184849_SHA256: {
            'sim_step_aob': FULL_SIM_STEP_27184849_AOB,
            'sim_step_callsite_aob': FULL_SIM_STEP_CALLSITE_27184849_AOB,
            'hud_seat_aob': FULL_HUD_SEAT_27184849_AOB,
            'camera_dump_aob': FULL_CAMERA_DUMP_27184849_AOB,
            'mouse_focus_aob': FULL_MOUSE_FOCUS_27184849_AOB,
            'mouse_grab_aob': FULL_MOUSE_GRAB_27184849_AOB,
            'sdl_flags_rva': FULL_SDL_WINDOW_FLAGS_27184849_RVA,
            'look_sync_aob': FULL_LOOK_SYNC_27184849_AOB,
            'look_sync_rva': FULL_LOOK_SYNC_27184849_RVA,
            'teleport_calls': FULL_PLAYER_TELEPORT_27184849_CALLS,
            'fly_calls': FULL_PLAYER_FLY_27184849_CALLS,
            'placement_calls': FULL_VEHICLE_PLACEMENT_27184849_CALLS,
            'model_paint_calls': FULL_VEHICLE_MODEL_PAINT_27184849_CALLS,
            'model_paint_profile_calls': FULL_VEHICLE_MODEL_PAINT_PROFILE_27184849_CALLS,
            'action_pressed_rva': FULL_ACTION_PRESSED_27184849_RVA,
            'action_axis_rva': FULL_ACTION_AXIS_27184849_RVA,
            'action_pressed_axis_call_rva': FULL_ACTION_PRESSED_AXIS_CALL_27184849_RVA,
            'gameplay_input_call_rva': FULL_GAMEPLAY_INPUT_CALL_27184849_RVA,
            'action_event_rva': FULL_ACTION_EVENT_27184849_RVA,
            'action_event_calls': FULL_ACTION_EVENT_27184849_CALLS,
            'action_table_rva': FULL_ACTION_TABLE_27184849_RVA,
            'action_table_bytes': FULL_ACTION_TABLE_27184849_BYTES,
            'wheel_drive_getters': FULL_WHEEL_DRIVE_27184849_GETTERS,
            'wheel_drive_calls': FULL_WHEEL_DRIVE_27184849_GETTER_CALLS,
            'traction_drive_getters': FULL_TRACTION_DRIVE_27184849_GETTERS,
            'traction_drive_calls': FULL_TRACTION_DRIVE_27184849_GETTER_CALLS,
            'top_speed_calls': FULL_TOP_SPEED_27184849_CALLS,
            'ship_class_call_rva': FULL_SHIP_CLASS_CALL_27184849_RVA,
            'ship_class_rva': FULL_SHIP_CLASS_27184849_RVA,
        },
    }
    full_profile = full_profiles.get(exe_hash)
    full = full_profile is not None
    resource_pattern = FULL_GAME_RESOURCE_OPEN_AOB if full else RESOURCE_OPEN_AOB
    pattern = parse_aob_pattern(resource_pattern)
    offset, count = scan_unique_aob(text_bytes, pattern)
    if count == 1 and offset is not None:
        result['overlay_supported'] = True
        result['native_menu_supported'] = full
        result['method'] = 'aob-scan'
        result['resource_open_rva'] = text_va + offset

        step_pattern = full_profile['sim_step_aob'] if full else SIM_STEP_AOB
        callsite_pattern = full_profile['sim_step_callsite_aob'] if full else SIM_STEP_CALLSITE_AOB
        sim_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(step_pattern))
        site_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(callsite_pattern))
        step_supported = sim_off is not None and site_off is not None
        if full and step_supported:
            step_disp, = struct.unpack_from('<i', text_bytes, site_off + 17)
            dt_disp, = struct.unpack_from('<i', text_bytes, site_off + 86)
            dt_rva = text_va + site_off + 90 + dt_disp
            dt_file = _rva_to_file_offset(sections, dt_rva, len(data))
            step_supported = (
                site_off + 21 + step_disp == sim_off
                and dt_file is not None and dt_file + 4 <= len(data)
                and 0.001 <= struct.unpack_from('<f', data, dt_file)[0] <= 0.25
            )
        if step_supported:
            result['tick_events_supported'] = True
            result['sim_step_rva'] = text_va + sim_off
            if full:
                result['game_session_supported'] = True
                ship_call_rva = full_profile['ship_class_call_rva']
                ship_class_rva = full_profile['ship_class_rva']
                ship_call_off = ship_call_rva - text_va
                result['vehicle_spawn_catalog_supported'] = (
                    0 <= ship_call_off <= len(text_bytes) - 5
                    and 0 <= ship_class_rva - text_va < len(text_bytes)
                    and text_bytes[ship_call_off] == 0xE8
                    and ship_call_rva + 5 + struct.unpack_from(
                        '<i', text_bytes, ship_call_off + 1
                    )[0] == ship_class_rva
                )
                look_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(full_profile['look_sync_aob']))
                result['env_control_supported'] = (
                    look_off is not None and text_va + look_off == full_profile['look_sync_rva']
                )

        if full:
            if step_supported:
                result['vehicle_physics_supported'] = _drive_getter_sites_present(
                    text_bytes, text_va, full_profile['wheel_drive_getters'], full_profile['wheel_drive_calls']
                )
                result['vehicle_traction_supported'] = _drive_getter_sites_present(
                    text_bytes, text_va, full_profile['traction_drive_getters'], full_profile['traction_drive_calls']
                )
                top_speed_calls = full_profile['top_speed_calls']
                result['vehicle_top_speed_supported'] = (
                    bool(top_speed_calls)
                    and (result['vehicle_physics_supported'] or result['vehicle_traction_supported'])
                    and all(
                        0 <= rva - text_va <= len(text_bytes) - 3
                        and text_bytes[rva - text_va:rva - text_va + 3] == b'\xff\x50\x28'
                        for rva in top_speed_calls
                    )
                )
            gameplay_input_call = full_profile['gameplay_input_call_rva']
            pressed_axis_call = full_profile['action_pressed_axis_call_rva']
            call_off = gameplay_input_call - text_va
            axis_call_off = pressed_axis_call - text_va
            table_file = _rva_to_file_offset(sections, full_profile['action_table_rva'], len(data))
            if (0 <= call_off <= len(text_bytes) - 5
                    and 0 <= axis_call_off <= len(text_bytes) - 5
                    and text_bytes[call_off] == 0xE8
                    and text_bytes[axis_call_off] == 0xE8
                    and table_file is not None and table_file + full_profile['action_table_bytes'] <= len(data)):
                disp, = struct.unpack_from('<i', text_bytes, call_off + 1)
                axis_disp, = struct.unpack_from('<i', text_bytes, axis_call_off + 1)
                if (gameplay_input_call + 5 + disp == full_profile['action_pressed_rva']
                        and pressed_axis_call + 5 + axis_disp == full_profile['action_axis_rva']):
                    result['input_api_supported'] = True
                    result['input_hook_rva'] = full_profile['action_axis_rva']
                    result['input_action_events_supported'] = all(
                        0 <= call - text_va <= len(text_bytes) - 5
                        and text_bytes[call - text_va] == 0xE8
                        and call + 5 + struct.unpack_from('<i', text_bytes, call - text_va + 1)[0]
                        == full_profile['action_event_rva']
                        for call in full_profile['action_event_calls']
                    )
        else:
            eval_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(INPUT_EVAL_SLOT_AOB))
            act_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(INPUT_ACTIVE_CHECK_AOB))
            frm_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(INPUT_FRAME_CALLSITE_AOB))
            if eval_off is not None and act_off is not None and frm_off is not None:
                result['input_api_supported'] = True
                result['input_hook_rva'] = text_va + act_off

        grab_pattern = full_profile['mouse_grab_aob'] if full else MOUSE_GRAB_GATE_AOB
        focus_pattern = full_profile['mouse_focus_aob'] if full else MOUSE_FOCUS_GATE_AOB
        grab_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(grab_pattern))
        focus_off, _ = scan_unique_aob(text_bytes, parse_aob_pattern(focus_pattern))
        if grab_off is not None and focus_off is not None:
            if full:
                focus_call, = struct.unpack_from('<i', text_bytes, focus_off + 9)
                focus_jump, = struct.unpack_from('<i', text_bytes, focus_off + 24)
                result['cursor_mode_supported'] = (
                    text_va + focus_off + 13 + focus_call == full_profile['sdl_flags_rva']
                    and focus_off + 28 + focus_jump == grab_off
                )
            else:
                result['cursor_mode_supported'] = True

        _, render_count = scan_unique_aob(text_bytes, parse_aob_pattern(IMGUI_RENDER_AOB))
        if full and render_count == 1:
            minimap, _ = scan_unique_aob(text_bytes, parse_aob_pattern(FULL_HUD_MINIMAP_AOB))
            seat, _ = scan_unique_aob(text_bytes, parse_aob_pattern(full_profile['hud_seat_aob']))
            result['native_hud_api_supported'] = minimap is not None or seat is not None
            result['map_api_supported'] = result['tick_events_supported'] and minimap is not None
        if result['tick_events_supported'] and render_count == 1:
            height, _ = scan_unique_aob(text_bytes, parse_aob_pattern(HEIGHT_AT_GRID_AOB))
            if height is not None and height + 112 <= len(text_bytes):
                result['world_api_supported'] = (
                    text_bytes[height + 68:height + 70] == bytes.fromhex('39 91')
                    and text_bytes[height + 82:height + 85] == bytes.fromhex('48 8B 81')
                    and text_bytes[height + 104:height + 108] == bytes.fromhex('C5 FA 10 81')
                )

            camera, _ = scan_unique_aob(
                text_bytes, parse_aob_pattern(full_profile['camera_dump_aob'] if full else CAMERA_DUMP_AOB)
            )
            if full:
                result['camera_api_supported'] = camera is not None
                result['player_teleport_supported'] = result['world_api_supported'] and _direct_calls_present(
                    text_bytes, text_va, full_profile['teleport_calls']
                )
                result['vehicle_teleport_supported'] = result['player_teleport_supported']
                result['player_fly_supported'] = (
                    result['player_teleport_supported']
                    and bool(full_profile['fly_calls'])
                    and _direct_calls_present(text_bytes, text_va, full_profile['fly_calls'])
                )
                result['vehicle_placement_supported'] = result['world_api_supported'] and _direct_calls_present(
                    text_bytes, text_va, full_profile['placement_calls']
                )
                result['vehicle_model_paint_supported'] = result['world_api_supported'] and _direct_calls_present(
                    text_bytes, text_va, full_profile['model_paint_calls']
                )
                result['vehicle_model_paint_profile_supported'] = (
                    result['vehicle_model_paint_supported'] and _direct_calls_present(
                        text_bytes, text_va, full_profile['model_paint_profile_calls']
                    )
                )
            elif camera is not None and camera + 0x7A <= len(text_bytes):
                yaw = struct.unpack_from('<I', text_bytes, camera + 4)[0]
                pitch = struct.unpack_from('<I', text_bytes, camera + 37)[0]
                result['camera_api_supported'] = yaw >= 0x20 and pitch == yaw + 4
        # Map bounds and native ImGui drawing helpers need a verified executable.
    return result
