// SPDX-License-Identifier: MIT
// kiln.gameplay.protect: the parts that need no game (host-tested in tests/protect_test.cpp): the kind rules, the
// object table and its snapshot, the reading of the input actions that need no interaction, slot numbering.
// Contract: native/core/abi/services/kiln_gameplay_protect.h; evidence: docs/re/admin-protect.md sections 2 and 3.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "services/kiln_gameplay_protect.h"

namespace kg::protect {

constexpr uint32_t kNoSlot = 0xFFFFFFFFu;
constexpr uint32_t kObjectDenies = KILN_GAMEPLAY_DENY_INTERACT | KILN_GAMEPLAY_DENY_LOOT | KILN_GAMEPLAY_DENY_TRANSFER |
                                   KILN_GAMEPLAY_DENY_BREAK | KILN_GAMEPLAY_DENY_ALTAR | KILN_GAMEPLAY_DENY_CRAFT;
constexpr uint8_t kComfortBed = 1;  // ComfortCategory.Bed (reflection)
constexpr uint8_t kInventoryIsPlayer = 1u << 0, kInventoryIsNpc = 1u << 1;  // InventoryFlags bits

// ---------------------------------------------------------------------------------------------------- kinds ----
// What the classifier reads of one entity (tick thread, the world's components).
struct KindFacts {
    bool player = false;          // PlayerInput (a player character)
    bool altar = false;           // BaseIdComponent
    bool npc = false;             // NpcCommon / NpcSetup / NpcDialog
    bool creature = false;        // Animal / Wildlife
    bool station = false;         // FactoryStation / Crafting
    bool attachment = false;      // InteractionAttachment (lie, sit)
    bool comfort = false;         // ComfortProvider readable
    uint8_t comfort_category = 0;
    bool portal = false;          // TeleportZone / TeleportZoneConnection
    bool spawn_point = false;     // PlayerSpawnPoint
    bool toggle = false;          // InteractionToggle
    bool path_grid = false;       // PathGridInteraction
    bool inventory = false;       // InventorySetup
    uint8_t inventory_flags = 0;  // InventorySetup.inventoryFlags
    bool offer = false;           // InteractionOffer / InteractionOfferRuntime
};

// One KILN_GAMEPLAY_KIND_* bit, or NONE. The order decides overlaps: an altar's inventory is an altar, a station's is a
// station, a villager's is an NPC.
inline uint32_t classify(const KindFacts& f) {
    if (f.player) return KILN_GAMEPLAY_KIND_NONE;
    if (f.altar) return KILN_GAMEPLAY_KIND_ALTAR;
    if (f.npc) return KILN_GAMEPLAY_KIND_NPC;
    if (f.creature) return KILN_GAMEPLAY_KIND_CREATURE;
    if (f.station) return KILN_GAMEPLAY_KIND_STATION;
    if (f.attachment && f.comfort && f.comfort_category == kComfortBed) return KILN_GAMEPLAY_KIND_BED;
    if (f.portal || f.spawn_point) return KILN_GAMEPLAY_KIND_PORTAL;
    if (f.toggle) return f.path_grid ? KILN_GAMEPLAY_KIND_DOOR : KILN_GAMEPLAY_KIND_SWITCH;
    if (f.inventory && !(f.inventory_flags & (kInventoryIsPlayer | kInventoryIsNpc))) return KILN_GAMEPLAY_KIND_CONTAINER;
    return f.offer || f.attachment ? KILN_GAMEPLAY_KIND_OTHER : KILN_GAMEPLAY_KIND_NONE;
}

// ------------------------------------------------------------------------------------------------- objects ----
struct Object {
    uint32_t id = 0;
    uint64_t owner = 0;
    uint32_t entity = 0;
    uint32_t deny = 0;
    uint32_t flags = 0;
    std::vector<uint64_t> allowed;
    std::vector<uint32_t> slots;  // sorted; empty = every slot
    std::string name;
    bool active = true;
    uint8_t template_guid[16] = {};
    bool have_template = false;
    uint64_t allowed_mask = 0;  // player entities 1..64 allowed now (bit e-1)
};

struct PlayerBits {
    uint32_t entity;
    uint64_t steam;
    bool admin;
};

inline uint64_t mask_for(const Object& o, const std::vector<PlayerBits>& players) {
    uint64_t m = 0;
    for (const auto& p : players) {
        if (p.entity < 1 || p.entity > 64) continue;
        const bool ok = ((o.flags & KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS) && p.admin) ||
                        (p.steam && std::find(o.allowed.begin(), o.allowed.end(), p.steam) != o.allowed.end());
        if (ok) m |= 1ull << (p.entity - 1);
    }
    return m;
}

// Immutable once published (the building hook reads it on workers).
struct ObjectSet {
    std::vector<Object> objects;  // active ones only
    uint32_t deny_union = 0;
    // The object that refuses `action` by `player` on `entity` (touching `slot` for TRANSFER), else 0.
    uint32_t check(uint32_t player, uint32_t entity, uint32_t action, uint32_t slot = kNoSlot) const {
        if (!(deny_union & action) || !entity || player < 1 || player > 1023) return 0;
        for (const auto& o : objects) {
            if (o.entity != entity || !(o.deny & action)) continue;
            if (player <= 64 && (o.allowed_mask & (1ull << (player - 1)))) continue;
            if (action == KILN_GAMEPLAY_DENY_TRANSFER && !o.slots.empty() && slot != kNoSlot &&
                !std::binary_search(o.slots.begin(), o.slots.end(), slot))
                continue;  // a move that touches only unprotected slots (an unknown slot counts as protected)
            return o.id;
        }
        return 0;
    }
};

enum Copy { CopyOk = 0, CopyBad = 1 };

inline Copy copy_in(const KilnGameplayObject* in, Object* o) {
    if (!in || in->size < sizeof(KilnGameplayObject)) return CopyBad;
    if (!in->entity || (in->entity >= 1 && in->entity <= 1023)) return CopyBad;
    if (!in->deny || (in->deny & ~kObjectDenies)) return CopyBad;
    if (in->allowed_count > 4096 || (in->allowed_count && !in->allowed_steam_ids)) return CopyBad;
    if (in->slot_count > 512 || (in->slot_count && !in->slots)) return CopyBad;
    o->entity = in->entity;
    o->deny = in->deny;
    o->flags = in->flags & KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS;
    o->allowed.assign(in->allowed_steam_ids, in->allowed_steam_ids + in->allowed_count);
    o->slots.assign(in->slots, in->slots + in->slot_count);
    std::sort(o->slots.begin(), o->slots.end());
    o->slots.erase(std::unique(o->slots.begin(), o->slots.end()), o->slots.end());
    const size_t n = in->name.ptr ? std::min<size_t>(in->name.len, 128) : 0;
    o->name.assign(in->name.ptr ? in->name.ptr : "", n);
    return CopyOk;
}

// ------------------------------------------------------------------------------------------- input actions ----
// Offsets inside PlayerInput (pi) and ServerConsumedPlayerInput (scpi), from sigdb gameplay-protect / gameplay.
struct InputLayout {
    // InventoryTransferAction (gameplay.transfer)
    int64_t tr_version = -1, tr_consumed = -1, tr_source = -1, tr_target = -1, tr_from_slot = -1, tr_to_slot = -1,
            tr_type = -1, tr_amount = -1;
    // SortInventoryAction, AreaDepositPermissionAction, UpgradeStorageAction (gameplay.container_ops)
    int64_t sort_version = -1, sort_consumed = -1, sort_target = -1;
    int64_t dep_version = -1, dep_consumed = -1, dep_target = -1, dep_enable = -1;
    int64_t up_version = -1, up_consumed = -1, up_storage = -1;
    // FlameAltarAction (gameplay.altar_actions)
    int64_t alt_version = -1, alt_consumed = -1, alt_base = -1, alt_type = -1;

    bool transfer() const {
        return tr_version >= 0 && tr_consumed >= 0 && tr_source >= 0 && tr_target >= 0 && tr_from_slot >= 0 &&
               tr_to_slot >= 0 && tr_type >= 0 && tr_amount >= 0;
    }
    bool container_ops() const {
        return sort_version >= 0 && sort_consumed >= 0 && sort_target >= 0 && dep_version >= 0 && dep_consumed >= 0 &&
               dep_target >= 0 && dep_enable >= 0 && up_version >= 0 && up_consumed >= 0 && up_storage >= 0;
    }
    bool altar() const { return alt_version >= 0 && alt_consumed >= 0 && alt_base >= 0 && alt_type >= 0; }
};

template <typename T>
inline T rd(const uint8_t* p, int64_t off) {
    T v;
    std::memcpy(&v, p + off, sizeof v);
    return v;
}

// A versioned action is pending when its version differs from the consumed one (what inventory_actions and
// base_player_action compare); both fields must be inside the components.
inline bool pending(const uint8_t* pi, uint32_t npi, const uint8_t* sc, uint32_t nsc, int64_t version, int64_t consumed,
                    int64_t last_field_end, uint32_t* out_version) {
    if (!pi || !sc || version < 0 || consumed < 0) return false;
    if (static_cast<uint64_t>(last_field_end) > npi || static_cast<uint64_t>(version) + 4 > npi ||
        static_cast<uint64_t>(consumed) + 4 > nsc)
        return false;
    const uint32_t v = rd<uint32_t>(pi, version);
    if (v == rd<uint32_t>(sc, consumed)) return false;
    *out_version = v;
    return true;
}

// The refusal: the game's own "already ran" mark.
inline void consume(uint8_t* sc, int64_t consumed, uint32_t version) { std::memcpy(sc + consumed, &version, 4); }

struct SlotId {
    uint32_t entity = 0;  // the 8-slot inventory entity
    uint8_t index = 0;
    bool none() const { return entity == 0 && index == 0; }
};

struct Transfer {
    uint32_t version = 0;
    uint32_t source = 0, target = 0;  // owner entities when the action names them (else 0)
    SlotId from, to;
    uint8_t type = 0;
    uint16_t amount = 0;
};

inline Transfer read_transfer(const uint8_t* pi, const InputLayout& l, uint32_t version) {
    Transfer t;
    t.version = version;
    t.source = rd<uint32_t>(pi, l.tr_source);
    t.target = rd<uint32_t>(pi, l.tr_target);
    t.from.entity = rd<uint32_t>(pi, l.tr_from_slot);
    t.from.index = pi[l.tr_from_slot + 4];
    t.to.entity = rd<uint32_t>(pi, l.tr_to_slot);
    t.to.index = pi[l.tr_to_slot + 4];
    t.type = pi[l.tr_type];
    t.amount = rd<uint16_t>(pi, l.tr_amount);
    return t;
}

inline int64_t transfer_end(const InputLayout& l) {
    return std::max({l.tr_source + 4, l.tr_target + 4, l.tr_from_slot + 8, l.tr_to_slot + 8, l.tr_type + 1, l.tr_amount + 2});
}

// The count a transfer asks for, from the source stack's count as the server holds it.
inline uint32_t transfer_count(uint8_t type, uint16_t amount, uint32_t stack) {
    switch (type) {
        case KILN_GAMEPLAY_TRANSFER_ONE: return stack ? 1u : 0u;
        case KILN_GAMEPLAY_TRANSFER_HALF: return (stack + 1) / 2;
        case KILN_GAMEPLAY_TRANSFER_ALL: return stack;
        case KILN_GAMEPLAY_TRANSFER_AMOUNT: return amount;
        default: return 0;
    }
}

// A slot's 0-based number over an owner's InventorySetup links (16 links of 8 slots), kNoSlot when the inventory is not
// one of them.
inline uint32_t slot_number(const uint32_t (&links)[16], SlotId s) {
    if (s.none() || s.index > 7) return kNoSlot;
    for (uint32_t i = 0; i < 16; ++i)
        if (links[i] && links[i] == s.entity) return i * 8 + s.index;
    return kNoSlot;
}

}  // namespace kg::protect
