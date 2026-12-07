#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <string_view>

namespace dt_hook {

struct VehiclePaintBackend {
    std::uintptr_t model_emplace = 0;
    std::uintptr_t area_emplace = 0;
    bool profile_supported = false;
    std::size_t active_palette_offset = 0x11220;
    std::size_t palette_dirty_offset = 0x11250;
    std::size_t profile_palette_offset = 0x11258;

    explicit operator bool() const { return model_emplace != 0 && area_emplace != 0; }
};

VehiclePaintBackend resolve_vehicle_paint_backend(HMODULE module, std::string_view executable_hash);

// Returns nullptr for accepted arguments or a stable error string.
const char* vehicle_paint_input_error(std::string_view model, std::string_view area,
                                      const std::array<float, 3>& rgb);

// Call only during the live local simulation tick, with the current Sim.
// Updates the active model palette. With save_in_profile, also updates the
// player's palette that the game saves during normal play. Returns nullptr on success.
const char* apply_vehicle_model_paint(const VehiclePaintBackend& backend, void* sim,
                                      std::string_view model, std::string_view area,
                                      const std::array<float, 3>& rgb, bool save_in_profile = false);

} // namespace dt_hook
