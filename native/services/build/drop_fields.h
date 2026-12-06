// SPDX-License-Identifier: MIT
// gate: binder worldState (drop facts behind kiln.build's owned terrain action)
// The same reflected configs kiln.worldtables reads, paired with build's qualified per-material lookup functions.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include "kiln_game_enum.hpp"

namespace kb {
struct DropFields {
    uint32_t bytes = 0;
    uint64_t item = 0, rate = 0;
    bool valid = false;
};
struct DropLayouts {
    DropFields building, terrain;
    std::string why;
    bool ok() const { return building.valid && terrain.valid; }
};
inline DropFields drop_fields(const KilnTypesApi* types, const char* type, const char* item, const char* rate, std::string& why) {
    DropFields f;
    f.bytes = kiln::game_enum::type_size(types, type);
    uint32_t item_bytes = 0, rate_bytes = 0;
    if (!f.bytes || !kiln::game_enum::field(types, type, item, &f.item, &item_bytes) || item_bytes != 16 ||
        !kiln::game_enum::field(types, type, rate, &f.rate, &rate_bytes) || rate_bytes != 4 ||
        f.item > f.bytes || f.bytes - f.item < item_bytes || f.rate > f.bytes || f.bytes - f.rate < rate_bytes) {
        why = std::string(type) + " needs an in-record 16-byte " + item + " and 4-byte " + rate + " (kiln.types)";
        return f;
    }
    f.valid = true;
    return f;
}
inline DropLayouts drop_layouts(const KilnTypesApi* types) {
    DropLayouts d;
    d.building = drop_fields(types, "keen::BuildingTerraformingConfig", "materialItem", "blocksPerLootItemExchangeRate", d.why);
    if (!d.building.valid) return d;
    d.terrain = drop_fields(types, "keen::TerrainTerraformingConfig", "terrainItem", "terrainPerLootItemExchangeRate", d.why);
    return d;
}
// Called inside the engine boundary's guard. The host fixture supplies readable bytes; never public game pointers.
inline bool copy_drop_fields(const DropFields& f, const void* config, size_t size, uint8_t guid[16], int32_t* rate) {
    if (!f.valid || !config || !guid || !rate || size < f.bytes || f.item > size || size - f.item < 16 ||
        f.rate > size || size - f.rate < 4) return false;
    const auto* bytes = static_cast<const uint8_t*>(config);
    std::memcpy(guid, bytes + f.item, 16);
    std::memcpy(rate, bytes + f.rate, 4);
    return *rate >= 0;
}
}
