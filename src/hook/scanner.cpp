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

} // namespace dt_hook
