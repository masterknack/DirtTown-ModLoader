#include "vehicle_paint.hpp"

#include "scanner.hpp"
#include "state.hpp"
#include "vehicle_paint_catalog.hpp"

#include <cmath>
#include <cstddef>
#include <cstring>

namespace dt_hook {
namespace {

struct VehiclePaintProfile {
    std::uintptr_t model_emplace_call_rva;
    std::uintptr_t model_emplace_rva;
    std::uintptr_t area_emplace_call_rva;
    std::uintptr_t area_emplace_rva;
    std::uintptr_t profile_model_emplace_call_rva;
    std::uintptr_t profile_write_call_rva;
    std::uintptr_t profile_write_rva;
    std::size_t active_palette_offset;
    std::size_t palette_dirty_offset;
    std::size_t profile_palette_offset;
};

// Native palette merge callsites on verified Steam public builds.
constexpr VehiclePaintProfile kVehiclePaint27140130{
    0x00CD03CC, 0x00C46430, 0x00CD03FD, 0x00C45F90, 0x00CCFB72, 0x0079E63E, 0x009D3290,
    0x11220, 0x11250, 0x11258,
};
constexpr VehiclePaintProfile kVehiclePaint27184849{
    0x00D1D49C, 0x00C8E770, 0x00D1D4CD, 0x00C8E2D0, 0x00D1CBE2, 0x007CC897, 0x00A0E060,
    0x113E0, 0x11410, 0x11418,
};

constexpr std::size_t kModelAreaTreeOffset = 0x40;
constexpr std::size_t kAreaRgbOffset = 0x40;
constexpr std::size_t kRgbBytes = 3 * sizeof(float);

struct NativePaintKeyView {
    const char* data;
    std::size_t size;
};

struct NativePaintTree {
    std::uint64_t comparator_storage;
    std::uint32_t sentinel_color;
    std::uint32_t sentinel_padding;
    const std::byte* root;
    const std::byte* leftmost;
    const std::byte* rightmost;
    std::size_t count;
};

static_assert(sizeof(NativePaintKeyView) == 0x10 && offsetof(NativePaintKeyView, size) == 0x08);
static_assert(sizeof(NativePaintTree) == 0x30 && offsetof(NativePaintTree, root) == 0x10 &&
              offsetof(NativePaintTree, count) == 0x28);
static_assert(offsetof(NativePaintTree, sentinel_color) == 0x08);
static_assert(sizeof(float) == 4);

using PaintEmplaceFn = std::byte* (__fastcall*)(std::byte*, const std::byte*,
                                              const NativePaintKeyView* const*);

bool writable(const void* ptr, std::size_t size) {
    MEMORY_BASIC_INFORMATION memory{};
    if (!ptr || VirtualQuery(ptr, &memory, sizeof(memory)) != sizeof(memory) ||
        memory.State != MEM_COMMIT || (memory.Protect & PAGE_GUARD)) {
        return false;
    }
    const DWORD protect = memory.Protect & 0xFF;
    if (protect != PAGE_READWRITE && protect != PAGE_WRITECOPY &&
        protect != PAGE_EXECUTE_READWRITE && protect != PAGE_EXECUTE_WRITECOPY) {
        return false;
    }
    const auto offset = reinterpret_cast<std::uintptr_t>(ptr) -
                        reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
    return offset < memory.RegionSize && size <= memory.RegionSize - offset;
}

const std::byte* tree_end(const std::byte* tree) {
    return tree + offsetof(NativePaintTree, sentinel_color);
}

bool valid_tree(const std::byte* tree) {
    if (!writable(tree, sizeof(NativePaintTree))) return false;

    NativePaintTree header{};
    std::memcpy(&header, tree, sizeof(header));
    const auto* sentinel = tree_end(tree);
    if (header.sentinel_color != 0) return false;
    if (header.count == 0) {
        return header.root == nullptr && header.leftmost == sentinel && header.rightmost == sentinel;
    }

    // Every nonempty tree root points back to its sentinel. The node base is
    // four machine words, followed by its string key at +0x20.
    constexpr std::size_t kParentOffset = 0x08;
    constexpr std::size_t kNodeBaseSize = 0x20;
    if (header.root == sentinel || header.leftmost == sentinel || header.rightmost == sentinel ||
        !writable(header.root, kNodeBaseSize) || !writable(header.leftmost, kNodeBaseSize) ||
        !writable(header.rightmost, kNodeBaseSize)) {
        return false;
    }
    const std::byte* parent = nullptr;
    std::memcpy(&parent, header.root + kParentOffset, sizeof(parent));
    return parent == sentinel;
}

std::byte* emplace(std::uintptr_t fn, std::byte* tree, const NativePaintKeyView& key) {
    const auto* view = &key;
    return reinterpret_cast<PaintEmplaceFn>(fn)(tree, tree_end(tree), &view);
}

std::byte* model_areas(const VehiclePaintBackend& backend, std::byte* models, const NativePaintKeyView& key) {
    auto* const model = emplace(backend.model_emplace, models, key);
    if (model == tree_end(models) || !writable(model, kModelAreaTreeOffset + sizeof(NativePaintTree))) {
        return nullptr;
    }
    auto* const areas = model + kModelAreaTreeOffset;
    return valid_tree(areas) ? areas : nullptr;
}

std::byte* part_color(const VehiclePaintBackend& backend, std::byte* areas, const NativePaintKeyView& key) {
    auto* const area = emplace(backend.area_emplace, areas, key);
    if (area == tree_end(areas) || !writable(area, kAreaRgbOffset + kRgbBytes)) return nullptr;
    return area + kAreaRgbOffset;
}

const char* paint_input_error(const VehiclePaintArea* paint, const std::array<float, 3>& rgb) {
    if (!paint) return "unsupported_paint_area";
    for (const float channel : rgb) {
        if (!std::isfinite(channel) || channel < 0.0f || channel > 1.0f) return "invalid_color";
    }
    return nullptr;
}

} // namespace

VehiclePaintBackend resolve_vehicle_paint_backend(HMODULE module, std::string_view executable_hash) {
    const VehiclePaintProfile* profile = nullptr;
    if (is_full_game_27140130(executable_hash)) profile = &kVehiclePaint27140130;
    else if (is_full_game_27184849(executable_hash)) profile = &kVehiclePaint27184849;
    if (!module || !profile) return {};

    const auto* base = reinterpret_cast<const std::uint8_t*>(module);
    const std::size_t image_size = module_pe_image_size(module);
    const std::uint8_t* text_start = nullptr;
    std::size_t text_size = 0;
    if (!find_pe_section(module, ".text", text_start, text_size)) return {};
    const auto text_rva = reinterpret_cast<std::uintptr_t>(text_start) -
                          reinterpret_cast<std::uintptr_t>(base);
    if (text_rva >= image_size || text_size > image_size - text_rva) return {};

    const auto in_text = [text_rva, text_size](std::uintptr_t rva, std::size_t length) {
        return rva >= text_rva && rva - text_rva < text_size && length <= text_size - (rva - text_rva);
    };
    const auto matches_call = [&](std::uintptr_t call, std::uintptr_t expected) {
        std::uintptr_t target = 0;
        return in_text(call, 5) && in_text(expected, 1) && base[call] == 0xE8 &&
               decode_rip_relative_rva(base, image_size, call, 1, 5, target) && target == expected;
    };
    if (!matches_call(profile->model_emplace_call_rva, profile->model_emplace_rva) ||
        !matches_call(profile->area_emplace_call_rva, profile->area_emplace_rva)) {
        return {};
    }

    const auto module_address = reinterpret_cast<std::uintptr_t>(base);
    const bool profile_supported = matches_call(profile->profile_model_emplace_call_rva, profile->model_emplace_rva) &&
                                   matches_call(profile->profile_write_call_rva, profile->profile_write_rva);
    return {
        module_address + profile->model_emplace_rva,
        module_address + profile->area_emplace_rva,
        profile_supported,
        profile->active_palette_offset,
        profile->palette_dirty_offset,
        profile->profile_palette_offset,
    };
}

const char* vehicle_paint_input_error(std::string_view model, std::string_view area,
                                      const std::array<float, 3>& rgb) {
    return paint_input_error(find_vehicle_paint_area(model, area), rgb);
}

const char* apply_vehicle_model_paint(const VehiclePaintBackend& backend, void* sim,
                                      std::string_view model, std::string_view area,
                                      const std::array<float, 3>& rgb, bool save_in_profile) {
    if (!backend) return "feature_unavailable";
    if (save_in_profile && !backend.profile_supported) return "profile_paint_unavailable";
    const auto* const paint = find_vehicle_paint_area(model, area);
    if (const char* error = paint_input_error(paint, rgb)) return error;
    if (!sim) return "local_gameplay_required";

    auto* const sim_bytes = static_cast<std::byte*>(sim);
    auto* const models = sim_bytes + backend.active_palette_offset;
    auto* const dirty = sim_bytes + backend.palette_dirty_offset;
    auto* const profile_models = save_in_profile ? sim_bytes + backend.profile_palette_offset : nullptr;
    if (!valid_tree(models) || !writable(dirty, 1)) return "palette_unavailable";
    if (profile_models && !valid_tree(profile_models)) return "profile_paint_unavailable";

    // The native helpers copy size + 1 bytes for nonempty keys. Use the
    // validated stock literals, whose storage includes the trailing NUL.
    const NativePaintKeyView model_key{paint->palette_model.data(), paint->palette_model.size()};
    const NativePaintKeyView area_key{paint->part.data(), paint->part.size()};
    auto* const areas = model_areas(backend, models, model_key);
    if (!areas) return "palette_unavailable";
    std::byte* profile_areas = nullptr;
    if (profile_models) {
        profile_areas = model_areas(backend, profile_models, model_key);
        if (!profile_areas) return "profile_paint_unavailable";
    }

    auto* const active_rgb = part_color(backend, areas, area_key);
    if (!active_rgb) return "palette_unavailable";
    if (profile_areas) {
        auto* const profile_rgb = part_color(backend, profile_areas, area_key);
        if (!profile_rgb) return "profile_paint_unavailable";
        // The game's regular writer serializes this whole profile palette.
        std::memcpy(profile_rgb, rgb.data(), kRgbBytes);
    }

    // Match the native scenario repaint at E8CC39/E8CC41 and E8CC4B.
    std::memcpy(active_rgb, rgb.data(), kRgbBytes);
    *dirty = std::byte{1};
    return nullptr;
}

} // namespace dt_hook
