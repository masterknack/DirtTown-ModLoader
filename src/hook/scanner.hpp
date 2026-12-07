#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dt_hook {

struct PatternByte {
    uint8_t value = 0;
    bool wildcard = false;
};

// Parse an IDA-style AOB string (e.g. "41 57 ?? 89") into PatternBytes.
bool parse_aob_pattern(const char* pattern_text, std::vector<PatternByte>& out);

// Scan a byte region for an AOB pattern. Returns true ONLY when exactly ONE match exists (fail-closed).
bool scan_unique_aob(const uint8_t* region, size_t region_size,
                     const std::vector<PatternByte>& pattern, size_t& match_offset_out,
                     size_t* match_count_out = nullptr);

// Locate a named PE64 section (e.g. ".text") inside a loaded module.
bool find_pe_section(HMODULE module, const char* section_name,
                     const uint8_t*& start_out, size_t& size_out);

// Resolve an imported function pointer directly from the module's PE64 Import Address Table (IAT).
void* resolve_pe_iat_function(HMODULE module, const char* function_name);

// High-level pattern scan over a loaded module's ".text" section.
bool scan_module_text_unique(HMODULE module, const char* pattern_text,
                             uintptr_t& rva_out, size_t* match_count_out = nullptr);

// Decode a RIP-relative 32-bit displacement inside a module (e.g. CALL rel32 or LEA/MOV [rip+disp32]).
bool decode_rip_relative_rva(const uint8_t* module_base, size_t image_size,
                             uintptr_t instr_rva, size_t disp_offset, size_t instr_len,
                             uintptr_t& target_rva_out);

// Return SizeOfImage for a loaded PE64 module (0 on invalid headers).
size_t module_pe_image_size(HMODULE module);

// Shared AOB patterns verified on Dirt Town Demo x64.
extern const char* const kResourceOpenAobPattern;
extern const char* const kFullGameResourceOpenAobPattern;
extern const char* const kImGuiRenderAobPattern;
extern const char* const kImGuiGetIOAobPattern;
extern const char* const kSimStepAobPattern;
extern const char* const kSimStepCallsiteAobPattern;
extern const char* const kFullSimStepAobPattern;
extern const char* const kFullSimStepCallsiteAobPattern;
extern const char* const kFullSimStep27184849AobPattern;
extern const char* const kFullSimStepCallsite27184849AobPattern;
extern const char* const kInputEvalSlotAobPattern;
extern const char* const kInputActiveCheckAobPattern;
extern const char* const kInputFrameCallsiteAobPattern;
extern const char* const kMouseGrabGateAobPattern;
extern const char* const kMouseFocusGateAobPattern;
extern const char* const kFullMouseFocusGateAobPattern;
extern const char* const kFullMouseGrabGateAobPattern;
extern const char* const kFullMouseFocusGate27184849AobPattern;
extern const char* const kFullMouseGrabGate27184849AobPattern;
extern const char* const kCameraDumpAobPattern;
extern const char* const kFullCameraDumpAobPattern;
extern const char* const kFullCameraDump27184849AobPattern;
extern const char* const kHeightAtGridAobPattern;
extern const char* const kHudMinimapAobPattern;
extern const char* const kFullHudMinimapAobPattern;
extern const char* const kFullHudSeatAobPattern;
extern const char* const kFullHudSeat27184849AobPattern;
extern const char* const kHudSiteMapAobPattern;
extern const char* const kHudMissionAobPattern;
extern const char* const kHudSeatAobPattern;
extern const char* const kHudStickCardAobPattern;
extern const char* const kHudBriefAobPattern;
extern const char* const kImGuiSetNextWindowPosAobPattern;
extern const char* const kImGuiEndAobPattern;
extern const char* const kImGuiImageAobPattern;
extern const char* const kImGuiAddImageAobPattern;
extern const char* const kLookSyncAobPattern;
extern const char* const kFullLookSync27184849AobPattern;

} // namespace dt_hook
