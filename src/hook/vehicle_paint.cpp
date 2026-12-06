#include "vehicle_paint.hpp"

#include "scanner.hpp"
#include "state.hpp"

#include <cmath>
#include <cstddef>
#include <cstring>

namespace dt_hook {
namespace {

// Native palette merge callsites on Steam public build 27140130.
constexpr std::uintptr_t kModelEmplaceCallRva = 0x00CD03CC;
constexpr std::uintptr_t kModelEmplaceRva = 0x00C46430;
constexpr std::uintptr_t kAreaEmplaceCallRva = 0x00CD03FD;
constexpr std::uintptr_t kAreaEmplaceRva = 0x00C45F90;

constexpr std::size_t kActivePaletteOffset = 0x11220;
constexpr std::size_t kPaletteDirtyOffset = 0x11250;
constexpr std::size_t kModelAreaTreeOffset = 0x40;
constexpr std::size_t kAreaRgbOffset = 0x40;

// Canonical paint keys in the stock machines/truck.toml and ui/paint/truck.toml.
constexpr char kPaintModel[] = "truck";
constexpr char kPaintArea[] = "hood";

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

} // namespace

VehiclePaintBackend resolve_vehicle_paint_backend(HMODULE module, std::string_view executable_hash) {
    if (!module || executable_hash != kFullGame27140130Sha256) return {};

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
    if (!matches_call(kModelEmplaceCallRva, kModelEmplaceRva) ||
        !matches_call(kAreaEmplaceCallRva, kAreaEmplaceRva)) {
        return {};
    }

    const auto module_address = reinterpret_cast<std::uintptr_t>(base);
    return {module_address + kModelEmplaceRva, module_address + kAreaEmplaceRva};
}

const char* vehicle_paint_input_error(std::string_view model, std::string_view area,
                                      const std::array<float, 3>& rgb) {
    if (model != kPaintModel || area != kPaintArea) return "unsupported_paint_area";
    for (const float channel : rgb) {
        if (!std::isfinite(channel) || channel < 0.0f || channel > 1.0f) return "invalid_color";
    }
    return nullptr;
}

const char* apply_vehicle_model_paint(const VehiclePaintBackend& backend, void* sim,
                                      std::string_view model, std::string_view area,
                                      const std::array<float, 3>& rgb) {
    if (!backend) return "feature_unavailable";
    if (const char* error = vehicle_paint_input_error(model, area, rgb)) return error;
    if (!sim) return "local_gameplay_required";

    auto* const sim_bytes = static_cast<std::byte*>(sim);
    auto* const models = sim_bytes + kActivePaletteOffset;
    auto* const dirty = sim_bytes + kPaletteDirtyOffset;
    if (!valid_tree(models) || !writable(dirty, 1)) return "palette_unavailable";

    // The native helpers copy size + 1 bytes for nonempty keys. Use the
    // validated stock literals, whose storage includes the trailing NUL.
    constexpr NativePaintKeyView model_key{kPaintModel, sizeof(kPaintModel) - 1};
    constexpr NativePaintKeyView area_key{kPaintArea, sizeof(kPaintArea) - 1};
    auto* const model_node = emplace(backend.model_emplace, models, model_key);
    if (model_node == tree_end(models) || !writable(model_node, kModelAreaTreeOffset + sizeof(NativePaintTree))) {
        return "palette_unavailable";
    }

    auto* const areas = model_node + kModelAreaTreeOffset;
    if (!valid_tree(areas)) return "palette_unavailable";
    auto* const area_node = emplace(backend.area_emplace, areas, area_key);
    constexpr std::size_t kRgbBytes = 3 * sizeof(float);
    if (area_node == tree_end(areas) || !writable(area_node, kAreaRgbOffset + kRgbBytes)) {
        return "palette_unavailable";
    }

    // Match the native scenario repaint at E8CC39/E8CC41 and E8CC4B.
    std::memcpy(area_node + kAreaRgbOffset, rgb.data(), kRgbBytes);
    *dirty = std::byte{1};
    return nullptr;
}

} // namespace dt_hook
