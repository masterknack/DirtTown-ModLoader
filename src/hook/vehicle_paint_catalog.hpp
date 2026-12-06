#pragma once

#include <string_view>

struct VehiclePaintArea {
    std::string_view model;
    std::string_view part;
    std::string_view palette_model;
};

// Stock shop areas, grouped by model. Bucket attachments use their paint_item keys.
inline constexpr VehiclePaintArea kVehiclePaintAreas[] = {
    {"compactor", "body", "compactor"},
    {"compactor", "roof", "compactor"},
    {"compactor", "frame", "compactor"},
    {"compactor", "bumper", "compactor"},
    {"compactor", "drum", "compactor"},
    {"compactor", "rims", "compactor"},
    {"compactor", "ladder", "compactor"},
    {"dozer", "hood", "dozer"},
    {"dozer", "cab", "dozer"},
    {"dozer", "fenders", "dozer"},
    {"dozer", "roof", "dozer"},
    {"dozer", "rear", "dozer"},
    {"dozer", "track_frames", "dozer"},
    {"dozer", "push_frame", "dozer"},
    {"dozer", "blade", "dozer"},
    {"dozer", "track_wheels", "dozer"},
    {"excavator", "house", "excavator"},
    {"excavator", "hood", "excavator"},
    {"excavator", "counterweight", "excavator"},
    {"excavator", "arm", "excavator"},
    {"excavator", "thumb", "excavator"},
    {"excavator", "bucket", "excavator_bucket"},
    {"excavator", "undercarriage", "excavator"},
    {"excavator", "track_wheels", "excavator"},
    {"hauler", "body", "hauler"},
    {"hauler", "bed", "hauler"},
    {"hauler", "rims", "hauler"},
    {"hauler", "frame", "hauler"},
    {"hauler", "mudguards", "hauler"},
    {"large_loader", "body", "large_loader"},
    {"large_loader", "rims", "large_loader"},
    {"large_loader", "arm", "large_loader"},
    {"large_loader", "bucket", "large_bucket"},
    {"large_loader", "fenders", "large_loader"},
    {"truck", "cab", "truck"},
    {"truck", "hood", "truck"},
    {"truck", "front_fenders", "truck"},
    {"truck", "stripe", "truck"},
    {"truck", "bed", "truck"},
    {"truck", "rack", "truck"},
    {"truck", "bumpers", "truck"},
    {"truck", "rear_fenders", "truck"},
    {"truck", "rims", "truck"},
};

inline const VehiclePaintArea* find_vehicle_paint_area(std::string_view model, std::string_view part)
{
    for (const auto& area : kVehiclePaintAreas) {
        if (area.model == model && area.part == part) {
            return &area;
        }
    }
    return nullptr;
}
