// SPDX-License-Identifier: MIT
// gate: binder gameplay (reflected pending-event payloads; each kind is checked independently after its own gate)
#pragma once
#include "kiln_game_enum.hpp"
#include "services/kiln_gameplay.h"

namespace kg::events {
struct Body {
    uint32_t size = 0;
    int64_t actor = -1, target = -1, id = -1, amount = -1, all = -1, bypass = -1;
    int64_t position = -1, extra = -1, slot = -1, hide = -1, time = -1;
    const char* why = "this event's reflected fields are missing or invalid";
    bool ok() const { return !why; }
    bool emit_ok() const { return ok() && time >= 0; }
};
struct Layout { Body craft, accept, loot, pickup, accepted, declined; };
inline Layout current;
inline bool field(const KilnTypesApi* types, const char* type, const char* name, uint32_t width, uint32_t limit, int64_t* out) {
    uint64_t at = 0; uint32_t size = 0;
    if (!kiln::game_enum::field(types, type, name, &at, &size) || (width && width != size) || at > limit || size > limit - at) return false;
    *out = static_cast<int64_t>(at);
    return true;
}
// Whether `base` is `type` or one of its base classes (KilnTypeInfo.inner of a struct; a base sits at offset 0).
inline bool derives(const KilnTypesApi* types, const char* type, const char* base) {
    const KilnType* want = types->type_by_name(KilnStr{base, std::strlen(base)});
    const KilnType* t = types->type_by_name(KilnStr{type, std::strlen(type)});
    for (int depth = 0; want && t && depth < 8; ++depth) {
        if (t == want) return true;
        KilnTypeInfo ti{};
        ti.size = sizeof ti;
        if (types->type_info(t, &ti) != KILN_OK || ti.kind != KILN_TYPE_STRUCT) return false;
        t = ti.inner;
    }
    return false;
}
inline Body common(const KilnTypesApi* types, const char* type, const char* actor, const char* target, const char* id, bool timestamp) {
    Body b;
    if (!types || !types->type_by_name || !types->type_info || !types->type_field) return b;
    b.size = kiln::game_enum::type_size(types, type);
    if (!b.size || b.size > 255 || !field(types, type, actor, sizeof(uint32_t), b.size, &b.actor) ||
        !field(types, type, target, sizeof(uint32_t), b.size, &b.target) ||
        !field(types, type, id, sizeof(uint32_t), b.size, &b.id)) return b;
    // Only the emitter reads the timestamp. A missing timestamp must not hold event observation or cancellation. The
    // offset is GameEvent's own, so it is this event's only when GameEvent is one of its bases; otherwise no injection.
    if (timestamp && derives(types, type, "keen::ecs::GameEvent")) field(types, "keen::ecs::GameEvent", "timeStamp", sizeof(int64_t), b.size, &b.time);
    b.why = nullptr;
    return b;
}
inline Layout resolve(const KilnTypesApi* types) {
    Layout l;
    constexpr auto craft = "keen::ecs::CraftRecipeEvent";
    l.craft = common(types, craft, "craftingOperatorId", "craftingStationId", "recipeId", true);
    if (l.craft.ok() && !field(types, craft, "recipeAmount", sizeof(uint16_t), l.craft.size, &l.craft.amount)) l.craft.why = "CraftRecipeEvent.recipeAmount is missing or invalid";
    l.accept = common(types, "keen::ecs::AcceptOfferedInteractionEvent", "guestEntityId", "hostEntityId", "offerId", true);
    constexpr auto loot = "keen::ecs::LootInteractionEvent";
    l.loot = common(types, loot, "guestId", "hostId", "offerId", true);
    if (l.loot.ok() && (!field(types, loot, "lootAll", sizeof(uint8_t), l.loot.size, &l.loot.all) ||
                        !field(types, loot, "bypassInteraction", sizeof(uint8_t), l.loot.size, &l.loot.bypass))) l.loot.why = "LootInteractionEvent flags are missing or invalid";
    l.accepted = common(types, "keen::ecs::InteractionAcceptedEvent", "guestEntityId", "hostEntityId", "offerId", false);
    l.declined = common(types, "keen::ecs::DeclinedInteraction", "guestEntityId", "hostEntityId", "offerId", false);
    constexpr auto pickup = "keen::ecs::PickupEvent";
    l.pickup = common(types, pickup, "pickedUpByEntityId", "pickedUpFromEntityId", "itemId", false);
    if (l.pickup.ok()) {
        int64_t slot = -1, entity = -1, index = -1;
        const auto slot_size = kiln::game_enum::type_size(types, "keen::InventorySlotId");
        if (!slot_size || !field(types, pickup, "position", sizeof(float) * 3, l.pickup.size, &l.pickup.position) ||
            !field(types, pickup, "itemCount", sizeof(uint32_t), l.pickup.size, &l.pickup.amount) ||
            !field(types, pickup, "hideInUi", sizeof(uint8_t), l.pickup.size, &l.pickup.hide) ||
            !field(types, pickup, "targetSlotId", slot_size, l.pickup.size, &slot) ||
            !field(types, "keen::InventorySlotId", "entityId", sizeof(uint32_t), slot_size, &entity) ||
            !field(types, "keen::InventorySlotId", "slotIndex", sizeof(uint8_t), slot_size, &index)) {
            l.pickup.why = "PickupEvent fields or InventorySlotId are missing or invalid";
        } else {
            l.pickup.extra = slot + entity; l.pickup.slot = slot + index;
        }
    }
    return l;
}
inline const Body* injection(const Layout& l, uint32_t kind) {
    switch (kind) {
    case KILN_GAMEPLAY_INJECT_CRAFT: return &l.craft;
    case KILN_GAMEPLAY_INJECT_INTERACT: return &l.accept;
    case KILN_GAMEPLAY_INJECT_LOOT: return &l.loot;
    default: return nullptr;
    }
}
}  // namespace kg::events
