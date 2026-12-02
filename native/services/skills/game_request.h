// SPDX-License-Identifier: MIT
// game_request.h: where kiln.skills' game_request (GameTree.GameRequest) reads and writes a player entity's components on
// the running build, from the game's own reflection (kiln.types by name), never an offset or a size compiled in.
//   ops 0-2   keen::ecs::PlayerInput.fromClient.unlockSkillAction {skillId, unlearnSkill, resetAllSkills, versionData}: what
//             the player's client sends; player_skilltree's input handler reads it when versionData differs from
//             ServerConsumedPlayerInput's. The component the world returns must be the build's PlayerInput: 1472 B on server
//             26430253 / client 26430625, 1480 B on server 27054986 / client 27054636 / 27063612, whose ClientCursorInput
//             grew after unlockSkillAction (kiln#175: the 1472 compiled in before refused every request there). The action
//             is at +0x180 on all five; sigdb's skills/input.unlock captures where the handler reads skillId, and the two
//             must agree (check_handler).
//   ops 3/6/7 (lab) keen::ecs::UnlockedSkillNodes {initialized, knownSkillNodes[n], unlockLevel[n]}
//   op 4 (lab) keen::ecs::PerkContainerNew.unlockedPerks; op 5 (lab) keen::ecs::SlotSelection.actionbarSlotSelection
//   op 8 (lab) keen::ecs::SlotSelection.equipment (one keen::InventorySlotId {entityId, slotIndex} per slot), on an entity
//             with keen::ecs::PlayerState (96 B on 26430253, 104 B on 27054986)
// Ops 0-2 refuse client-owned players (hosts too), or unknown ownership, before writing: InputApply replaces their
// PlayerInput from the client's queue. Clientless entities keep this diagnostic path.
// A part the build's reflection does not describe (or describes in a shape Kiln does not write) is off with a reason;
// the others still run. Pure, no game: host test tests/test_game_request.cpp (both layouts, a fake kiln.types).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "kiln_game_enum.hpp"
#include "services/kiln_players.h"

namespace kiln::skills::request {

struct Input {        // ops 0-2, offsets from the start of the PlayerInput component
    uint32_t size = 0;
    uint32_t skill_id = 0, unlearn = 0, reset_all = 0, version = 0;
};
struct Unlocked {     // ops 3, 6, 7
    uint32_t size = 0, initialized = 0, ids = 0, levels = 0, slots = 0;
};
struct Byte {         // ops 4, 5: one byte of a component of `size` bytes
    uint32_t size = 0, at = 0;
};
struct Equip {        // op 8
    uint32_t player_state = 0;                   // keen::ecs::PlayerState's size: the entity is a player
    uint32_t size = 0, at = 0, bytes = 0;        // SlotSelection, its equipment field
    uint32_t count = 0, stride = 0, entity = 0, index = 0;  // InventorySlotId slots: entityId (u32), slotIndex (u8)
};
struct Layout {
    bool types = false;  // kiln.types answered
    Input input;
    std::string input_why;  // empty: resolved
    Unlocked unlocked;
    std::string unlocked_why;
    Byte perks;
    std::string perks_why;
    Byte hotbar;
    std::string hotbar_why;
    Equip equip;
    std::string equip_why;
};

namespace detail {

// An own field of the struct `type` (typedefs off on both sides): its offset, its type's size and qualified name.
inline bool field(const KilnTypesApi* t, std::string_view type, std::string_view name, uint64_t* at, uint32_t* size,
                  std::string* field_type = nullptr) {
    if (!t || !t->type_by_name || !t->type_info || !t->type_field) return false;
    auto strip = [&](const KilnType* ty, KilnTypeInfo* info) -> const KilnType* {
        for (int i = 0; ty && i < 8; ++i) {
            *info = KilnTypeInfo{};
            info->size = sizeof *info;
            if (t->type_info(ty, info) != KILN_OK) return nullptr;
            if (info->kind != KILN_TYPE_TYPEDEF) return ty;
            ty = info->inner;
        }
        return nullptr;
    };
    KilnTypeInfo ti{};
    const KilnType* st = strip(t->type_by_name(KilnStr{type.data(), type.size()}), &ti);
    if (!st || ti.kind != KILN_TYPE_STRUCT) return false;
    for (uint32_t i = 0; i < ti.field_count; ++i) {
        KilnTypeField f{};
        if (t->type_field(st, i, &f) != KILN_OK || !f.name.ptr || f.name.len != name.size() ||
            std::memcmp(f.name.ptr, name.data(), name.size()) != 0)
            continue;
        KilnTypeInfo fi{};
        if (!strip(f.type, &fi)) return false;
        *at = f.offset;
        *size = fi.type_size;
        if (field_type) field_type->assign(fi.qualified_name.ptr ? fi.qualified_name.ptr : "", fi.qualified_name.len);
        return true;
    }
    return false;
}

inline std::string hex(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

// `type`.`name` of exactly `want` bytes at `base` + its offset, all inside `limit` bytes: the absolute offset in *out.
inline std::string sized(const KilnTypesApi* t, std::string_view type, std::string_view name, uint32_t want, uint64_t base,
                         uint32_t limit, uint32_t* out, std::string* field_type = nullptr) {
    uint64_t at = 0;
    uint32_t n = 0;
    const std::string where = std::string(type) + "." + std::string(name);
    if (!field(t, type, name, &at, &n, field_type)) return "this build's reflection has no " + where;
    if (want && n != want) return where + " is " + std::to_string(n) + " bytes on this build, not the " + std::to_string(want) + " Kiln writes";
    if (base + at + n > limit) return where + " (+" + hex(base + at) + ", " + std::to_string(n) + " B) lies outside " + std::to_string(limit) + " bytes";
    *out = static_cast<uint32_t>(base + at);
    return {};
}

inline std::string input(const KilnTypesApi* t, Input* out) {
    constexpr std::string_view kInput = "keen::ecs::PlayerInput";
    const uint32_t size = kiln::game_enum::type_size(t, kInput);
    if (!size) return "this build's reflection has no keen::ecs::PlayerInput";
    uint64_t from = 0, action = 0;
    uint32_t n = 0;
    std::string data, act;
    if (!field(t, kInput, "fromClient", &from, &n, &data) || from + n > size)
        return "this build's keen::ecs::PlayerInput has no fromClient inside its " + std::to_string(size) + " bytes";
    if (!field(t, data, "unlockSkillAction", &action, &n, &act) || from + action + n > size)
        return "this build's " + data + " (PlayerInput.fromClient) has no unlockSkillAction";
    const uint64_t base = from + action;
    Input L;
    L.size = size;
    std::string why, version_type;
    uint32_t version_data = 0;
    if (!(why = sized(t, act, "skillId", sizeof(uint32_t), base, size, &L.skill_id)).empty() ||
        !(why = sized(t, act, "unlearnSkill", sizeof(uint8_t), base, size, &L.unlearn)).empty() ||
        !(why = sized(t, act, "resetAllSkills", sizeof(uint8_t), base, size, &L.reset_all)).empty() ||
        !(why = sized(t, act, "versionData", 0, base, size, &version_data, &version_type)).empty() ||
        !(why = sized(t, version_type, "version", sizeof(uint32_t), version_data, size, &L.version)).empty())
        return why;
    *out = L;
    return {};
}

inline std::string unlocked(const KilnTypesApi* t, Unlocked* out) {
    constexpr std::string_view kU = "keen::ecs::UnlockedSkillNodes";
    const uint32_t size = kiln::game_enum::type_size(t, kU);
    if (!size) return "this build's reflection has no keen::ecs::UnlockedSkillNodes";
    Unlocked L;
    L.size = size;
    uint64_t at = 0;
    uint32_t ids = 0, levels = 0;
    std::string why;
    if (!(why = sized(t, kU, "initialized", sizeof(uint8_t), 0, size, &L.initialized)).empty()) return why;
    if (!field(t, kU, "knownSkillNodes", &at, &ids) || at + ids > size) return "this build's reflection has no " + std::string(kU) + ".knownSkillNodes";
    L.ids = static_cast<uint32_t>(at);
    if (!field(t, kU, "unlockLevel", &at, &levels) || at + levels > size) return "this build's reflection has no " + std::string(kU) + ".unlockLevel";
    L.levels = static_cast<uint32_t>(at);
    const uint32_t id = kiln::game_enum::type_size(t, "keen::SkillNodeId"), level = kiln::game_enum::type_size(t, "keen::SkillUnlockLevel");
    if (id != sizeof(uint32_t) || level != sizeof(uint8_t))
        return "keen::SkillNodeId / keen::SkillUnlockLevel are " + std::to_string(id) + " / " + std::to_string(level) +
               " bytes on this build, not the u32 id and level byte Kiln writes";
    L.slots = ids / id;
    if (!L.slots || L.slots * id != ids || levels / level != L.slots)
        return std::string(kU) + "'s knownSkillNodes (" + std::to_string(ids) + " B) and unlockLevel (" + std::to_string(levels) +
               " B) do not hold one id and one level per slot";
    *out = L;
    return {};
}

inline std::string byte(const KilnTypesApi* t, std::string_view type, std::string_view name, Byte* out) {
    const uint32_t size = kiln::game_enum::type_size(t, type);
    if (!size) return "this build's reflection has no " + std::string(type);
    Byte L;
    L.size = size;
    std::string why = sized(t, type, name, sizeof(uint8_t), 0, size, &L.at);
    if (why.empty()) *out = L;
    return why;
}

inline std::string equip(const KilnTypesApi* t, Equip* out) {
    constexpr std::string_view kSlots = "keen::ecs::SlotSelection", kSlot = "keen::InventorySlotId";
    Equip L;
    L.player_state = kiln::game_enum::type_size(t, "keen::ecs::PlayerState");
    if (!L.player_state) return "this build's reflection has no keen::ecs::PlayerState";
    L.size = kiln::game_enum::type_size(t, kSlots);
    if (!L.size) return "this build's reflection has no keen::ecs::SlotSelection";
    uint64_t at = 0;
    if (!field(t, kSlots, "equipment", &at, &L.bytes) || at + L.bytes > L.size) return "this build's reflection has no keen::ecs::SlotSelection.equipment";
    L.at = static_cast<uint32_t>(at);
    L.stride = kiln::game_enum::type_size(t, kSlot);
    std::string why;
    if (!(why = sized(t, kSlot, "entityId", sizeof(uint32_t), 0, L.stride, &L.entity)).empty() ||
        !(why = sized(t, kSlot, "slotIndex", sizeof(uint8_t), 0, L.stride, &L.index)).empty())
        return why;
    L.count = L.bytes / L.stride;
    if (!L.count || L.count * L.stride != L.bytes)
        return "keen::ecs::SlotSelection.equipment (" + std::to_string(L.bytes) + " B) is not a run of keen::InventorySlotId (" +
               std::to_string(L.stride) + " B)";
    *out = L;
    return {};
}

}  // namespace detail

// The layout of every request on the build kiln.types describes (null: none, every part off with a reason).
inline Layout resolve(const KilnTypesApi* t) {
    Layout L;
    L.types = t && t->type_by_name && t->type_info && t->type_field;
    if (!L.types) {
        const std::string no = "kiln.types is not loaded: this build's reflection (where the fields are) cannot be read";
        L.input_why = L.unlocked_why = L.perks_why = L.hotbar_why = L.equip_why = no;
        return L;
    }
    L.input_why = detail::input(t, &L.input);
    L.unlocked_why = detail::unlocked(t, &L.unlocked);
    L.perks_why = detail::byte(t, "keen::ecs::PerkContainerNew", "unlockedPerks", &L.perks);
    L.hotbar_why = detail::byte(t, "keen::ecs::SlotSelection", "actionbarSlotSelection", &L.hotbar);
    L.equip_why = detail::equip(t, &L.equip);
    return L;
}

// sigdb's skills/input.unlock is where the game's own input handler reads skillId (captured from its code, per build).
// When it was captured it must be the reflection's offset: a request written anywhere else is never read.
inline std::string check_handler(const Input& L, bool captured, int64_t handler) {
    if (!captured || handler == static_cast<int64_t>(L.skill_id)) return {};
    return "the game's unlock handler reads skillId at +" + detail::hex(static_cast<uint64_t>(handler)) +
           " (sigdb skills/input.unlock), this build's reflection puts PlayerInput.fromClient.unlockSkillAction.skillId at +" +
           detail::hex(L.skill_id);
}

// InputApply replaces PlayerInput from the client's queued input (including on a hosting client). Writing a new
// version here can be lost, or make the client's previous action differ from the consumed version and run again.
// Until a client-owned request path is proven, only entities absent from the live player records may use this one.
// Do not use list()/get()'s last-Pre snapshot, a peer != 0 test (the host is local), or an entity-id range guess.
inline std::string client_input_reason(const KilnPlayersApi* players, KilnEntity entity) {
    if (!players || players->header.size < sizeof(KilnPlayersApi) || !players->status || !players->raw_slot)
        return "kiln.players live records are unavailable: cannot establish that this entity has no client input";
    KilnPlayersStatus status{};
    status.size = sizeof status;
    if (players->status(&status) != KILN_OK || !status.records || status.source != KILN_PLAYERS_SOURCE_RECORDS ||
        status.simulated || !status.layout_ok || !status.slots || status.slots > KILN_PLAYERS_MAX_SLOTS)
        return "kiln.players has no trustworthy live records: cannot establish that this entity has no client input";
    for (uint32_t slot = 0; slot < status.slots; ++slot) {
        KilnPlayerSlotRaw record{};
        record.size = sizeof record;
        if (players->raw_slot(slot, &record) != KILN_OK)
            return "kiln.players cannot read a live record: cannot establish that this entity has no client input";
        if (record.state && record.entity == entity)
            return "this player has a client: the game's input queue can overwrite or replay a server-side skill request; "
                   "GameRequest unlock/unlearn/reset is only supported for clientless entities";
    }
    return {};
}

// An unlock (op 0), unlearn (1) or reset (2) request into a clientless entity's PlayerInput of L.size bytes: the action's
// fields and a new version (the handler runs when it differs from the consumed one). The caller guards the access.
inline KilnResult write_unlock(uint8_t* in, const Input& L, uint32_t op, uint32_t node,
                               const KilnPlayersApi* players, KilnEntity entity, std::string* why) {
    *why = client_input_reason(players, entity);
    if (!why->empty()) return KILN_ERR_UNAVAILABLE;
    std::memcpy(in + L.skill_id, &node, sizeof node);
    in[L.unlearn] = op == 1;
    in[L.reset_all] = op == 2;
    uint32_t ver;
    std::memcpy(&ver, in + L.version, sizeof ver);
    ++ver;
    std::memcpy(in + L.version, &ver, sizeof ver);
    return KILN_OK;
}

}  // namespace kiln::skills::request
