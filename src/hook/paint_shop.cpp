#include "state.hpp"
#include "paint_shop.hpp"

#include <array>
#include <bit>
#include <cmath>

namespace dt_hook {
namespace {

struct PaintShopProfile {
    uintptr_t swatch_rva;
    uintptr_t swatch_loop_return_rva;
    uintptr_t native_palette_rva;
};

constexpr PaintShopProfile kPaintShop27140130{0x01277B80, 0x0127D3C5, 0x01C25B60};
constexpr PaintShopProfile kPaintShop27184849{0x012EA210, 0x012EFFD1, 0x01CA70A0};
constexpr size_t kStockCount = 24;
constexpr size_t kCustomCount = 2;

using Swatch = uintptr_t(*)(void*, const char*, uint64_t, uint64_t, const float*);
Swatch g_draw_swatch = nullptr;
uintptr_t g_loop_return = 0;
uintptr_t g_palette = 0;
std::atomic<bool> g_installed{false};
std::mutex g_paint_mutex;

struct Paint {
    std::array<char, 112> label{};
    float rgb[3]{};
};
std::array<Paint, kCustomCount> g_paints{};
size_t g_paint_count = 0;

struct Point { float x; float y; };

uintptr_t draw_swatch(void* context, const char* label, uint64_t position,
                      uint64_t size, const float* rgb) {
    const uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    const uintptr_t result = g_draw_swatch(context, label, position, size, rgb);
    if (caller != g_loop_return) return result;

    // The original loop visits both cells of each row, then the next row.
    // Reuse the game's spacing and append a single row after the stock palette.
    thread_local Point previous_left{};
    thread_local Point last_left{};
    thread_local void* recorded_context = nullptr;
    thread_local unsigned int captured = 0;
    constexpr size_t stride = sizeof(float) * 3;
    const uintptr_t address = reinterpret_cast<uintptr_t>(rgb);
    const Point current = std::bit_cast<Point>(position);
    if (address == g_palette + (kStockCount - 4) * stride) {
        previous_left = current;
        recorded_context = context;
        captured = 1;
    } else if (address == g_palette + (kStockCount - 2) * stride) {
        last_left = current;
        captured = captured == 1 && recorded_context == context ? 2 : 0;
    } else if (address == g_palette + (kStockCount - 1) * stride) {
        const bool valid = captured == 2 && recorded_context == context;
        captured = 0;
        const float row_stride = last_left.y - previous_left.y;
        if (!valid || !std::isfinite(current.x) || !std::isfinite(current.y) || !std::isfinite(last_left.x) ||
            !std::isfinite(row_stride) || row_stride <= 0.0f || current.x <= last_left.x ||
            std::abs(current.y - last_left.y) > 0.5f || !world_hud_local_gameplay_active()) {
            return result;
        }
        std::array<Paint, kCustomCount> paints;
        size_t count;
        {
            std::lock_guard<std::mutex> guard(g_paint_mutex);
            paints = g_paints;
            count = g_paint_count;
        }
        for (size_t i = 0; i < count; ++i) {
            const Point cell{i == 0 ? last_left.x : current.x, current.y + row_stride};
            g_draw_swatch(context, paints[i].label.data(), std::bit_cast<uint64_t>(cell), size, paints[i].rgb);
        }
    }
    return result;
}

} // namespace

bool install_paint_shop_hook() {
    if (g_overlay_mode != "DYNAMIC") return false;
    const PaintShopProfile* profile = nullptr;
    if (is_full_game_27140130(g_game_executable_hash)) profile = &kPaintShop27140130;
    else if (is_full_game_27184849(g_game_executable_hash)) profile = &kPaintShop27184849;
    if (!profile) return false;
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!base) return false;
    const auto target = reinterpret_cast<void*>(base + profile->swatch_rva);
    constexpr uint8_t expected[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x55, 0x57, 0x56, 0x53};
    if (std::memcmp(target, expected, sizeof(expected)) != 0) return false;
    g_loop_return = base + profile->swatch_loop_return_rva;
    g_palette = base + profile->native_palette_rva;
    void* original = nullptr;
    if (MH_CreateHook(target, reinterpret_cast<void*>(&draw_swatch), &original) != MH_OK) return false;
    g_draw_swatch = reinterpret_cast<Swatch>(original);
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        return false;
    }
    g_installed.store(true, std::memory_order_release);
    return true;
}

bool paint_shop_available() {
    return g_installed.load(std::memory_order_acquire);
}

const char* paint_shop_add(const std::string& id, const double (&rgb)[3]) {
    if (id.empty() || id.size() > 100 || !std::all_of(id.begin(), id.end(), [](unsigned char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-';
        })) return "invalid_id";
    for (double value : rgb) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0) return "invalid_color";
    }
    const std::string label = "##dt." + id;
    std::lock_guard<std::mutex> guard(g_paint_mutex);
    for (size_t i = 0; i < g_paint_count; ++i) {
        if (label == g_paints[i].label.data()) return "duplicate_id";
    }
    if (g_paint_count == kCustomCount) return "palette_full";
    Paint& paint = g_paints[g_paint_count++];
    std::memcpy(paint.label.data(), label.c_str(), label.size() + 1);
    for (size_t i = 0; i < 3; ++i) paint.rgb[i] = static_cast<float>(rgb[i]);
    return nullptr;
}

size_t paint_shop_count() {
    std::lock_guard<std::mutex> guard(g_paint_mutex);
    return g_paint_count;
}

void paint_shop_truncate(size_t count) {
    std::lock_guard<std::mutex> guard(g_paint_mutex);
    g_paint_count = std::min(count, g_paint_count);
}

} // namespace dt_hook
