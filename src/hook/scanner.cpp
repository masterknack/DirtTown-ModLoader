#include "scanner.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace dt_hook {

// Shared DIGP resource_open prologue (verified unique across dirttown.exe .text).
const char* const kResourceOpenAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 "
    "48 81 EC 28 04 00 00 "
    "48 89 D6 48 8D 54 24 70 49 89 CD "
    "C6 84 24 80 00 00 00 00 "
    "48 8D AC 24 80 00 00 00 "
    "48 C7 44 24 78 00 00 00 00 "
    "48 89 6C 24 70 "
    "E8 ?? ?? ?? ?? "
    "89 C3 84 C0 74 ?? "
    "E8 ?? ?? ?? ?? "
    "49 89 F0 48 8D 54 24 70 48 89 C1 "
    "E8 ?? ?? ?? ??";

// Resource open in the full Steam build 27140130. Keep in sync with pe_scan.py.
const char* const kFullGameResourceOpenAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 "
    "48 81 EC 28 04 00 00 "
    "48 8D BC 24 80 00 00 00 49 89 CC 48 8D 74 24 70 48 89 D3 "
    "48 89 7C 24 70 C6 84 24 80 00 00 00 00 "
    "48 C7 44 24 78 00 00 00 00 E8 ?? ?? ?? ?? "
    "48 85 C0 74 ?? 49 8B 54 24 08 49 8B 0C 24 49 89 F0 "
    "E8 ?? ?? ?? ?? 84 C0 74 ??";

// Dear ImGui::Render() prologue (verified unique across dirttown.exe .text).
const char* const kImGuiRenderAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 "
    "48 81 EC B8 00 00 00 "
    "0F 11 B4 24 A0 00 00 00 "
    "48 8B 1D ?? ?? ?? ?? "
    "8B 43 04 39 43 08 74 08 "
    "E8 ?? ?? ?? ??";

// Dear ImGui::GetIO() + ImGui::GetIO(ImGuiContext*) pair (verified unique across dirttown.exe .text).
const char* const kImGuiGetIOAobPattern =
    "48 8B 05 ?? ?? ?? ?? 48 83 C0 30 C3 "
    "0F 1F 40 00 48 8D 41 30 C3";

// Fixed-timestep Sim::step(Sim*) prologue (verified unique across dirttown.exe .text).
const char* const kSimStepAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 "
    "48 81 EC B8 02 00 00 "
    "C5 F8 11 B4 24 10 02 00 00 "
    "C5 F8 11 BC 24 20 02 00 00 "
    "C5 78 11 84 24 30 02 00 00 "
    "C5 78 11 8C 24 40 02 00 00 "
    "C5 78 11 94 24 50 02 00 00 "
    "C5 78 11 9C 24 60 02 00 00 "
    "C5 78 11 A4 24 70 02 00 00 "
    "C5 78 11 AC 24 80 02 00 00 "
    "C5 78 11 B4 24 90 02 00 00 "
    "C5 78 11 BC 24 A0 02 00 00 "
    "48 8D 84 24 9F 01 00 00 "
    "48 89 CB 48 83 E0 E0 "
    "48 89 44 24 58 "
    "E8 ?? ?? ?? ?? "
    "48 89 D9 "
    "E8 ?? ?? ?? ?? "
    "C5 FA 10 35 ?? ?? ?? ?? "
    "48 8B 05 ?? ?? ?? ?? "
    "C5 FA 11 30 "
    "E8 ?? ?? ?? ?? "
    "C5 F9 EF C0 48 89 D9 "
    "48 89 83 B0 F8 00 00 "
    "48 89 83 B8 F8 00 00";

// Interactive gameplay loop Sim::step callsite + g_sim_dt load (verified unique across dirttown.exe .text).
// Offsets: +16 CALL Sim::step (disp +17, len 5); +26 VCVTSS2SD xmm0, xmm8, [rip+disp32] (disp +30, len 8).
const char* const kSimStepCallsiteAobPattern =
    "E8 ?? ?? ?? ?? "
    "48 89 D9 "
    "48 89 84 24 70 06 00 00 "
    "E8 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? "
    "C5 BA 5A 05 ?? ?? ?? ?? "
    "C5 33 5C C8 "
    "41 83 C5 01 "
    "48 89 84 24 78 06 00 00 "
    "C6 84 24 C6 05 00 00 01 "
    "C5 79 2F C8";

// Full Steam build 27140130. The gameplay call is at +16 and its fixed-step constant at +82.
const char* const kFullSimStepAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 06 00 00 "
    "C5 F8 11 B4 24 F0 05 00 00 C5 F8 11 BC 24 00 06 00 00 C5 78 11 84 24 10 06 00 00 "
    "C5 78 11 8C 24 20 06 00 00 C5 78 11 94 24 30 06 00 00 C5 78 11 9C 24 40 06 00 00 "
    "C5 78 11 A4 24 50 06 00 00 C5 78 11 AC 24 60 06 00 00 C5 78 11 B4 24 70 06 00 00 "
    "C5 78 11 BC 24 80 06 00 00 48 8D 84 24 5F 05 00 00 48 89 CB 48 83 E0 E0 48 89 C6";
const char* const kFullSimStepCallsiteAobPattern =
    "E8 ?? ?? ?? ?? 4C 89 F1 48 89 84 24 B0 0A 00 00 E8 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 2B 84 24 B0 0A 00 00 78 ?? C4 E1 AB 2A C0 "
    "C4 C2 A1 AB 86 A0 65 01 00 C5 FB 58 84 24 60 20 00 00 C5 FB 11 84 24 60 20 00 00 "
    "E8 ?? ?? ?? ?? C5 FB 10 8C 24 00 1E 00 00 C5 AA 5A 05 ?? ?? ?? ??";

// Full Steam build 27184849. The gameplay call is at +16 and its fixed-step constant at +82.
const char* const kFullSimStep27184849AobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC A8 06 00 00 "
    "C5 F8 11 B4 24 00 06 00 00 C5 F8 11 BC 24 10 06 00 00 C5 78 11 84 24 20 06 00 00 "
    "C5 78 11 8C 24 30 06 00 00 C5 78 11 94 24 40 06 00 00 C5 78 11 9C 24 50 06 00 00 "
    "C5 78 11 A4 24 60 06 00 00 C5 78 11 AC 24 70 06 00 00 C5 78 11 B4 24 80 06 00 00 "
    "C5 78 11 BC 24 90 06 00 00 48 8D 84";
const char* const kFullSimStepCallsite27184849AobPattern =
    "E8 ?? ?? ?? ?? 48 89 D9 48 89 84 24 08 0B 00 00 E8 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 2B 84 24 08 0B 00 00 78 ?? C4 E1 C3 2A C0 "
    "C4 E2 B9 AB 83 20 6B 01 00 C5 FB 58 84 24 C0 21 00 00 C5 FB 11 84 24 C0 21 00 00 "
    "E8 ?? ?? ?? ?? C5 FB 10 8C 24 60 1F 00 00 C5 C2 5A 05 ?? ?? ?? ??";

// Single binding-slot evaluator float(const BindingSlot*, const InputSnapshot*, u8, u8, u32) (verified unique).
const char* const kInputEvalSlotAobPattern =
    "48 83 EC 38 "
    "C5 F0 57 C9 "
    "0F B6 41 06 "
    "49 89 D3 49 89 CA "
    "8B 54 24 60 "
    "84 C0 74 36 "
    "3C 02 0F 84 ?? ?? ?? ?? "
    "3C 03 0F 84 ?? ?? ?? ?? "
    "3C 01 0F 84 ?? ?? ?? ??";

// Per-frame Bindings/InputSnapshot active check (verified unique across dirttown.exe .text).
// Offsets: +0x40 LEA r9, [rip+disp32] -> ActionDesc table (disp +0x43, len 7);
//          +0x55 LEA r15, [r9+imm32] -> table byte size (imm32 at +0x58).
const char* const kInputActiveCheckAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 "
    "48 83 EC 38 "
    "4C 8B 11 "
    "8D 42 FE "
    "80 FA 06 "
    "4D 89 C5 "
    "41 0F 94 C7 "
    "3C 01 "
    "41 0F 96 C6 "
    "3C 03 "
    "40 0F 96 C7 "
    "45 89 F3 "
    "3C 04 "
    "0F 96 C3 "
    "45 08 FB "
    "0F 85 ?? ?? ?? ?? "
    "80 FA 05 "
    "4C 8D 0D ?? ?? ?? ?? "
    "4C 8D 35 ?? ?? ?? ?? "
    "40 0F 94 C6 "
    "80 FA 04 "
    "4D 8D B9 ?? ?? ?? ??";

// Full-frame InputSnapshot callsite in main gameplay loop (verified unique across dirttown.exe .text).
// Offset +50: CALL input_active_check (disp +51, len 5).
const char* const kInputFrameCallsiteAobPattern =
    "48 8D 84 24 70 0F 00 00 "
    "44 89 FA 4C 89 F1 "
    "C4 E1 F9 6E D0 "
    "48 8D 84 24 60 20 00 00 "
    "4C 8D 84 24 60 0C 00 00 "
    "C4 E3 E9 22 C0 01 "
    "C5 FA 7F 84 24 78 0C 00 00 "
    "E8 ?? ?? ?? ?? "
    "84 C0 75 16";

// Main gameplay loop relative-mouse transition gate (verified unique across dirttown.exe .text).
// Offset +8: CALL SDL_GetWindowFlags thunk (disp +9, len 5);
// Offset +34: CMP al, [rsp+0x140] (target of mouse focus gate JMP).
const char* const kMouseGrabGateAobPattern =
    "48 8B 8C 24 F8 98 03 00 "
    "E8 ?? ?? ?? ?? "
    "A8 01 "
    "0F 85 ?? ?? ?? ?? "
    "66 66 2E 0F 1F 84 00 00 00 00 00 "
    "31 C0 "
    "3A 84 24 40 01 00 00 "
    "74 1C "
    "88 84 24 40 01 00 00 "
    "0F B6 94 24 40 01 00 00 "
    "48 8B 8C 24 F8 98 03 00 "
    "E8 ?? ?? ?? ??";

// Main gameplay loop SDL_WINDOW_INPUT_FOCUS gate for relative mouse mode (verified unique).
// Offset +8: CALL SDL_GetWindowFlags thunk (disp +9, len 5);
// Offset +20: JMP rel32 -> kMouseGrabGate + 34 (disp +21, len 5).
const char* const kMouseFocusGateAobPattern =
    "48 8B 8C 24 F8 98 03 00 "
    "E8 ?? ?? ?? ?? "
    "48 C1 E8 09 "
    "83 E0 01 "
    "E9 ?? ?? ?? ??";

const char* const kFullMouseFocusGateAobPattern =
    "48 8B 8C 24 F8 F5 04 00 E8 ?? ?? ?? ?? 48 C1 E8 09 48 89 C3 83 E3 01 E9 ?? ?? ?? ??";
const char* const kFullMouseGrabGateAobPattern =
    "3A 9C 24 A0 00 00 00 74 ?? 48 8B 8C 24 F8 F5 04 00 0F B6 D3 E8 ?? ?? ?? ?? 88 9C 24 A0 00 00 00";
const char* const kFullMouseFocusGate27184849AobPattern =
    "48 8B 8C 24 68 F8 04 00 E8 ?? ?? ?? ?? 48 C1 E8 09 48 89 C6 83 E6 01 E9 ?? ?? ?? ??";
const char* const kFullMouseGrabGate27184849AobPattern =
    "40 3A B4 24 00 01 00 00 74 ?? 48 8B 8C 24 68 F8 04 00 40 0F B6 D6 E8 ?? ?? ?? ?? 40 88 B4 24 00 01 00 00";

// Main gameplay loop [camera] dump block (verified unique across dirttown.exe .text).
// Offsets: +4 disp32 = Sim* yaw offset (0x19EE0); +37 disp32 = Sim* pitch offset (0x19EE4).
const char* const kCameraDumpAobPattern =
    "C5 7A 10 93 ?? ?? ?? ?? "
    "4C 8D 84 24 ?? ?? ?? ?? "
    "48 8D 94 24 ?? ?? ?? ?? "
    "C5 78 11 D0 "
    "E8 ?? ?? ?? ?? "
    "C5 7A 10 AB ?? ?? ?? ??";

// Full gameplay camera dump starts by reading yaw, pitch and mode from Sim.
const char* const kFullCameraDumpAobPattern =
    "C4 41 7A 10 AE C0 43 03 00 48 8D 8C 24 30 09 00 00 C4 41 7A 10 A6 C4 43 03 00 C5 78 11 E9 C5 78 11 E2 E8 ?? ?? ?? ?? 41 8B 86 E0 3E 03 00";
const char* const kFullCameraDump27184849AobPattern =
    "C5 7A 10 AB A0 4A 03 00 C5 7A 10 A3 A4 4A 03 00 48 8D 8C 24 80 09 00 00 C5 78 11 E2 C5 78 11 E9 E8 ?? ?? ?? ?? 8B 83 C0 45 03 00";

// Pure read-only terrain heightmap query float(const Sim*, float x, float z) (verified unique).
// Offsets: +4 cell_size, +28 grid_oz, +47 grid_ox, +60 grid_nx (all disp32 on Sim*).
const char* const kHeightAtGridAobPattern =
    "C5 FA 10 81 ?? ?? ?? ?? "
    "C5 EA 5E D0 C5 F2 5E C8 "
    "C4 E3 69 0A D2 09 C5 FA 2C D2 "
    "2B 91 ?? ?? ?? ?? "
    "41 89 D1 "
    "C4 E3 71 0A C9 09 C5 FA 2C C1 "
    "2B 81 ?? ?? ?? ?? "
    "41 09 C1 78 ?? "
    "44 8B 81 ?? ?? ?? ?? "
    "41 39 C0 7E";

// Native HUD window renderers (each verified unique across dirttown.exe .text).
const char* const kFullHudMinimapAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 58 02 00 00 C5 F8 11 B4 24 B0 01 00 00 C5 F8 11 BC 24 C0 01 00 00 "
    "C5 78 11 84 24 D0 01 00 00 C5 78 11 8C 24 E0 01 00 00 C5 78 11 94 24 F0 01 00 00 "
    "C5 78 11 9C 24 00 02 00 00 C5 78 11 A4 24 10 02 00 00 C5 78 11 AC 24 20 02 00 00 "
    "C5 78 11 B4 24 30 02 00 00 C5 78 11 BC 24 40 02 00 00 C5 C0 57 FF 48 89 CE 44 89 CD 49 89 D5 4C 89 C3";
const char* const kFullHudSeatAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC B8 06 00 00 C5 F8 11 B4 24 40 06 00 00 C5 F8 11 BC 24 50 06 00 00";
const char* const kFullHudSeat27184849AobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC C8 06 00 00 C5 F8 11 B4 24 50 06 00 00 C5 F8 11 BC 24 60 06 00 00 "
    "C5 78 11 84 24 70 06 00 00 C5 78 11 8C 24 80 06 00 00 C5 78 11 94 24 90 06 00 00 C5 78 11 9C 24 A0 06 00 00 "
    "C5 78 11 A4 24 B0 06 00 00 44 88 84 24 20 07 00 00 48 89 CB 48 89 D6";

const char* const kHudMinimapAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC D8 01 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? "
    "C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? "
    "C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? "
    "C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? "
    "C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? "
    "C5 C0 57 FF";

const char* const kHudSiteMapAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC A8 04 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? "
    "C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? "
    "C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? "
    "C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? "
    "C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? "
    "C5 C8 57 F6";

const char* const kHudMissionAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 02 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? "
    "C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? "
    "C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? "
    "C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? "
    "C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? "
    "48 8B 9C 24 ?? ?? ?? ?? 0F B6 AC 24";

const char* const kHudSeatAobPattern =
    "41 57 41 56 55 57 56 53 48 81 EC 98 07 00 00";

const char* const kHudStickCardAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 78 02 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? "
    "C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? "
    "C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? "
    "C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? "
    "C5 78 11 B4 24 ?? ?? ?? ?? C5 78 11 BC 24 ?? ?? ?? ?? "
    "89 D3";

const char* const kHudBriefAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 38 01 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? C5 F8 11 BC 24 ?? ?? ?? ?? "
    "C5 78 11 84 24 ?? ?? ?? ?? C5 78 11 8C 24 ?? ?? ?? ?? "
    "C5 78 11 94 24 ?? ?? ?? ?? C5 78 11 9C 24 ?? ?? ?? ?? "
    "C5 78 11 A4 24 ?? ?? ?? ?? C5 78 11 AC 24 ?? ?? ?? ?? "
    "48 89 CD";

// Dear ImGui helpers used for native HUD positioning, extension, and map marker projection.
const char* const kImGuiSetNextWindowPosAobPattern =
    "48 8B 05 ?? ?? ?? ?? 48 8B 09 83 88 ?? ?? ?? ?? ?? 48 89 88 ?? ?? ?? ?? 49 8B 08";

const char* const kImGuiEndAobPattern =
    "57 56 53 48 83 EC 30 48 8B 1D ?? ?? ?? ?? 48 63 B3";

const char* const kImGuiImageAobPattern =
    "41 57 41 56 55 57 56 53 48 81 EC D8 00 00 00 0F 11 B4 24 ?? ?? ?? ?? 0F 11 BC 24";

const char* const kImGuiAddImageAobPattern =
    "41 56 41 55 41 54 55 57 56 53 48 83 EC 40 8B B4 24";

// Per-frame Look* / Sim* sync helper (0x00475350, verified unique across dirttown.exe .text).
const char* const kLookSyncAobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 98 04 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? 48 89 CB 4C";
const char* const kFullLookSync27184849AobPattern =
    "41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC A8 04 00 00 "
    "C5 F8 11 B4 24 ?? ?? ?? ?? 48 89 CB 4C";

namespace {

int hex_nibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

bool valid_pe64_headers(HMODULE module, const uint8_t*& base_out,
                        const IMAGE_NT_HEADERS64*& nt_out, size_t& image_size_out) {
    if (!module) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) || dos->e_lfanew > 0x100000) {
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return false;
    }
    if (nt->OptionalHeader.SizeOfImage < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64)) {
        return false;
    }
    base_out = base;
    nt_out = nt;
    image_size_out = nt->OptionalHeader.SizeOfImage;
    return true;
}

} // namespace

bool parse_aob_pattern(const char* pattern_text, std::vector<PatternByte>& out) {
    out.clear();
    if (!pattern_text || !*pattern_text) return false;
    const char* cur = pattern_text;
    while (*cur) {
        while (*cur && std::isspace(static_cast<unsigned char>(*cur))) ++cur;
        if (!*cur) break;
        const char* token_start = cur;
        while (*cur && !std::isspace(static_cast<unsigned char>(*cur))) ++cur;
        const size_t len = static_cast<size_t>(cur - token_start);
        if ((len == 1 && token_start[0] == '?') ||
            (len == 2 && token_start[0] == '?' && token_start[1] == '?')) {
            out.push_back({0, true});
            continue;
        }
        if (len != 2) {
            out.clear();
            return false;
        }
        const int hi = hex_nibble(token_start[0]);
        const int lo = hex_nibble(token_start[1]);
        if (hi < 0 || lo < 0) {
            out.clear();
            return false;
        }
        out.push_back({static_cast<uint8_t>((hi << 4) | lo), false});
    }
    if (out.empty()) return false;
    // Require at least one concrete byte.
    const bool has_concrete = std::any_of(out.begin(), out.end(),
        [](const PatternByte& b) { return !b.wildcard; });
    if (!has_concrete) {
        out.clear();
        return false;
    }
    return true;
}

bool scan_unique_aob(const uint8_t* region, size_t region_size,
                     const std::vector<PatternByte>& pattern, size_t& match_offset_out,
                     size_t* match_count_out) {
    match_offset_out = 0;
    if (match_count_out) *match_count_out = 0;
    if (!region || pattern.empty() || region_size < pattern.size()) return false;

    // Anchor on the first concrete byte for fast scanning.
    size_t anchor_index = 0;
    while (anchor_index < pattern.size() && pattern[anchor_index].wildcard) {
        ++anchor_index;
    }
    if (anchor_index >= pattern.size()) return false;
    const uint8_t anchor_byte = pattern[anchor_index].value;

    size_t matches = 0;
    size_t first_match = 0;
    const size_t max_base = region_size - pattern.size();
    size_t pos = anchor_index;
    while (pos <= max_base + anchor_index) {
        const void* found = std::memchr(region + pos, anchor_byte,
                                        (max_base + anchor_index) - pos + 1);
        if (!found) break;
        const size_t hit = static_cast<size_t>(static_cast<const uint8_t*>(found) - region);
        const size_t base = hit - anchor_index;
        bool ok = true;
        for (size_t i = 0; i < pattern.size(); ++i) {
            if (!pattern[i].wildcard && region[base + i] != pattern[i].value) {
                ok = false;
                break;
            }
        }
        if (ok) {
            if (matches == 0) first_match = base;
            ++matches;
            if (matches > 1 && !match_count_out) {
                return false;
            }
        }
        pos = hit + 1;
    }
    if (match_count_out) *match_count_out = matches;
    if (matches != 1) return false;
    match_offset_out = first_match;
    return true;
}

bool find_pe_section(HMODULE module, const char* section_name,
                     const uint8_t*& start_out, size_t& size_out) {
    start_out = nullptr;
    size_out = 0;
    if (!section_name || !*section_name) return false;

    const uint8_t* base = nullptr;
    const IMAGE_NT_HEADERS64* nt = nullptr;
    size_t image_size = 0;
    if (!valid_pe64_headers(module, base, nt, image_size)) return false;

    const IMAGE_SECTION_HEADER* sections = IMAGE_FIRST_SECTION(nt);
    const WORD count = nt->FileHeader.NumberOfSections;
    for (WORD i = 0; i < count; ++i) {
        char name_buf[9]{};
        std::memcpy(name_buf, sections[i].Name, 8);
        if (std::strcmp(name_buf, section_name) != 0) continue;
        const size_t va = sections[i].VirtualAddress;
        const size_t vs = sections[i].Misc.VirtualSize ? sections[i].Misc.VirtualSize
                                                       : sections[i].SizeOfRawData;
        if (va == 0 || vs == 0 || va >= image_size || vs > image_size - va) return false;
        start_out = base + va;
        size_out = vs;
        return true;
    }
    return false;
}

void* resolve_pe_iat_function(HMODULE module, const char* function_name) {
    if (!function_name || !*function_name) return nullptr;
    const uint8_t* base = nullptr;
    const IMAGE_NT_HEADERS64* nt = nullptr;
    size_t image_size = 0;
    if (!valid_pe64_headers(module, base, nt, image_size)) return nullptr;

    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0 || dir.VirtualAddress >= image_size) {
        return nullptr;
    }

    const size_t max_descriptors = (image_size - dir.VirtualAddress) / sizeof(IMAGE_IMPORT_DESCRIPTOR);
    const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (size_t d = 0; d < max_descriptors; ++d) {
        if (desc[d].Name == 0 && desc[d].FirstThunk == 0 && desc[d].OriginalFirstThunk == 0) {
            break;
        }
        const DWORD ilt_rva = desc[d].OriginalFirstThunk ? desc[d].OriginalFirstThunk : desc[d].FirstThunk;
        const DWORD iat_rva = desc[d].FirstThunk;
        if (ilt_rva == 0 || iat_rva == 0 || ilt_rva >= image_size || iat_rva >= image_size) {
            continue;
        }
        const size_t max_entries = std::min(image_size - ilt_rva, image_size - iat_rva) / sizeof(ULONGLONG);
        const auto* ilt = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + ilt_rva);
        const auto* iat = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + iat_rva);
        for (size_t i = 0; i < max_entries; ++i) {
            const ULONGLONG entry = ilt[i].u1.AddressOfData;
            if (entry == 0) break;
            if (IMAGE_SNAP_BY_ORDINAL64(entry)) continue;
            const size_t hint_rva = static_cast<size_t>(entry);
            if (hint_rva + 3 >= image_size) continue;
            const auto* import_by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + hint_rva);
            const size_t max_name_len = image_size - (hint_rva + offsetof(IMAGE_IMPORT_BY_NAME, Name));
            const size_t name_len = ::strnlen(import_by_name->Name, max_name_len);
            if (name_len == max_name_len) continue;
            if (std::strcmp(import_by_name->Name, function_name) == 0) {
                const uintptr_t resolved = static_cast<uintptr_t>(iat[i].u1.Function);
                if (resolved != 0) {
                    return reinterpret_cast<void*>(resolved);
                }
            }
        }
    }
    return nullptr;
}

bool scan_module_text_unique(HMODULE module, const char* pattern_text,
                             uintptr_t& rva_out, size_t* match_count_out) {
    rva_out = 0;
    if (match_count_out) *match_count_out = 0;
    std::vector<PatternByte> pattern;
    if (!parse_aob_pattern(pattern_text, pattern)) return false;
    const uint8_t* text_start = nullptr;
    size_t text_size = 0;
    if (!find_pe_section(module, ".text", text_start, text_size)) return false;
    size_t offset = 0;
    if (!scan_unique_aob(text_start, text_size, pattern, offset, match_count_out)) {
        return false;
    }
    const auto base_addr = reinterpret_cast<uintptr_t>(module);
    const auto text_addr = reinterpret_cast<uintptr_t>(text_start);
    rva_out = (text_addr - base_addr) + offset;
    return true;
}

size_t module_pe_image_size(HMODULE module) {
    const uint8_t* base = nullptr;
    const IMAGE_NT_HEADERS64* nt = nullptr;
    size_t image_size = 0;
    if (!valid_pe64_headers(module, base, nt, image_size)) return 0;
    return image_size;
}

bool decode_rip_relative_rva(const uint8_t* module_base, size_t image_size,
                             uintptr_t instr_rva, size_t disp_offset, size_t instr_len,
                             uintptr_t& target_rva_out) {
    target_rva_out = 0;
    if (!module_base || disp_offset + sizeof(int32_t) > instr_len) return false;
    if (instr_rva > image_size || instr_len > image_size - instr_rva) return false;
    int32_t disp = 0;
    std::memcpy(&disp, module_base + instr_rva + disp_offset, sizeof(disp));
    const int64_t next_ip = static_cast<int64_t>(instr_rva + instr_len);
    const int64_t target = next_ip + static_cast<int64_t>(disp);
    if (target < 0 || static_cast<uint64_t>(target) >= static_cast<uint64_t>(image_size)) {
        return false;
    }
    target_rva_out = static_cast<uintptr_t>(target);
    return true;
}

} // namespace dt_hook
