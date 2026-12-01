// SPDX-License-Identifier: MIT
// The AI target components of two game builds for the host tests: the layouts the binder must derive (kOld: server
// 26430253 = client 26430625; kNew: server 27054986), and a fake kiln.types serving each build's reflection of
// keen::ecs::DynamicAggro, AggroTarget, AggroTargetPathQuery, SelectedTargets and TargetInfo exactly as the exes' type
// tables have them (every field, offset and type size; read with the game-update lane's structdump,
// out/game-update-27054986/gu-final/work/structs-{old,new,client}.tsv and struct-diff-old-new.txt). Kinds are kiln.types'
// (sigdb/types/server/*.json: EntityId { uint32 id }, Time { sint64 value }, uint16, Bitmask8<LockedTargetFlags>).
// Fields the binder does not touch are opaque structs of their size. Build::mutate edits a copy (broken reflections).
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../ai_target_codec.h"
#include "services/kiln_types.h"

namespace aibuilds {

namespace at = kw::aitarget;

// server 26430253 and client 26430625 (the binder's former compiled-in constants)
inline const at::Layout kOld = [] {
    at::Layout l;
    l.aggro_size = 0xb20, l.targets = 0, l.target_count = 6, l.target_stride = 0x1b0, l.target_entity = 0x34;
    l.queries = 0xa20, l.query_stride = 0x28, l.query_next = 0x08, l.switch_timer = 0xb10, l.allow_switches = 0xb18;
    l.selected_size = 0x888, l.infos = 0, l.info_count = 16, l.info_stride = 0x88, l.info_entity = 0x64;
    l.info_counter = 0x80, l.info_flags = 0x82;
    return l;
}();
// server 27054986: AggroTarget lost faction (+0x50) and renamed targetId -> currentTargetId, 0x1b0 -> 0x1a8
inline const at::Layout kNew = [] {
    at::Layout l = kOld;
    l.aggro_size = 0xaf0, l.target_stride = 0x1a8, l.queries = 0x9f0, l.switch_timer = 0xae0, l.allow_switches = 0xae8;
    return l;
}();

struct Node {
    std::string name;
    uint8_t kind = KILN_TYPE_STRUCT;
    uint32_t size = 0;
    std::string inner;  // base class, element or typedef target
    struct Field {
        std::string name;
        uint64_t offset;
        std::string type;
    };
    std::vector<Field> fields;
};

// One build's reflection (a copy may be edited); serve() makes it the KilnTypesApi of the process (one at a time).
struct Build {
    std::map<std::string, Node> nodes;
    void add(Node n) { nodes[n.name] = std::move(n); }
    // an opaque struct of `size` named `name` (a field type the binder never reads)
    std::string opaque(const std::string& name, uint32_t size) {
        if (!nodes.count(name)) add(Node{name, KILN_TYPE_STRUCT, size, "", {}});
        return name;
    }
    Node* find(const std::string& name) {
        auto it = nodes.find(name);
        return it == nodes.end() ? nullptr : &it->second;
    }
    Node::Field* field(const std::string& type, const std::string& name) {
        if (Node* n = find(type))
            for (auto& f : n->fields)
                if (f.name == name) return &f;
        return nullptr;
    }
};

inline void scalars(Build& b) {
    b.add(Node{"keen::uint8", KILN_TYPE_U8, 1, "", {}});
    b.add(Node{"keen::uint16", KILN_TYPE_U16, 2, "", {}});
    b.add(Node{"keen::uint32", KILN_TYPE_U32, 4, "", {}});
    b.add(Node{"keen::sint64", KILN_TYPE_S64, 8, "", {}});
    b.add(Node{"keen::float", KILN_TYPE_F32, 4, "", {}});
    b.add(Node{"keen::bool", KILN_TYPE_BOOL, 1, "", {}});
    b.add(Node{"keen::ecs::Component", KILN_TYPE_STRUCT, 1, "", {}});
    b.add(Node{"keen::ecs::EntityId", KILN_TYPE_STRUCT, 4, "", {{"id", 0, "keen::uint32"}}});
    b.add(Node{"keen::Time", KILN_TYPE_STRUCT, 8, "", {{"value", 0, "keen::sint64"}}});
    b.add(Node{"keen::ecs::LockedTargetFlags", KILN_TYPE_ENUM, 1, "keen::uint8", {}});
    b.add(Node{"keen::Bitmask8<keen::ecs::LockedTargetFlags>", KILN_TYPE_BITMASK8, 1, "keen::ecs::LockedTargetFlags", {}});
}

inline void selected_targets(Build& b) {
    b.add(Node{"keen::ecs::TargetInfo", KILN_TYPE_STRUCT, 136, "",
               {{"targetTransform", 0, b.opaque("keen::WorldTransform", 56)},
                {"targetingOffset", 56, b.opaque("keen::ecs::Offset", 40)},
                {"targetRootEntityId", 96, "keen::ecs::EntityId"},
                {"targetEntityId", 100, "keen::ecs::EntityId"},
                {"targetSnappingBoxId", 104, b.opaque("keen::ecs::SnappingBoxId", 8)},
                {"targetImportance", 112, b.opaque("keen::ecs::TargetImportance", 1)},
                {"colliderId", 120, b.opaque("keen::ecs::ColliderId", 8)},
                {"changeCounter", 128, "keen::uint16"},
                {"flags", 130, "keen::Bitmask8<keen::ecs::LockedTargetFlags>"}}});
    b.add(Node{"keen::StaticArray<keen::ecs::TargetInfo,16>", KILN_TYPE_STATIC_ARRAY, 2176, "keen::ecs::TargetInfo", {}});
    b.add(Node{"keen::ecs::SelectedTargets", KILN_TYPE_STRUCT, 2184, "keen::ecs::Component",
               {{"targets", 0, "keen::StaticArray<keen::ecs::TargetInfo,16>"},
                {"interactionSequencePredictionHelper", 2176, b.opaque("keen::actor::SequenceResourceId", 4)}}});
}

inline void path_query(Build& b) {
    b.add(Node{"keen::ecs::AggroTargetPathQuery", KILN_TYPE_STRUCT, 40, "",
               {{"queryId", 0, b.opaque("keen::ecs::PathQueryId", 4)},
                {"nextCheckTime", 8, "keen::Time"},
                {"lastStart", 16, b.opaque("keen::float3", 12)},
                {"lastTarget", 28, b.opaque("keen::float3", 12)}}});
    b.add(Node{"keen::StaticArray<keen::ecs::AggroTargetPathQuery,6>", KILN_TYPE_STATIC_ARRAY, 240,
               "keen::ecs::AggroTargetPathQuery", {}});
}

// server 26430253 (= client 26430625)
inline Build old_build() {
    Build b;
    scalars(b);
    selected_targets(b);
    path_query(b);
    const std::string pools = b.opaque("keen::StaticArray<keen::ecs::AggroPoolData,3>", 48);
    const std::string damage = b.opaque("keen::ecs::AggroDamageStateArray", 64);
    b.add(Node{"keen::ecs::AggroTarget", KILN_TYPE_STRUCT, 432, "",
               {{"aggroPools", 0, pools},
                {"state", 48, b.opaque("keen::ecs::AggroTargetState", 1)},
                {"entityId", 52, "keen::ecs::EntityId"},
                {"lastLineOfSightQueryTime", 56, "keen::Time"},
                {"lineOfSightState", 64, b.opaque("keen::ecs::LineOfSightState", 1)},
                {"lastStateChangeTime", 72, "keen::Time"},
                {"faction", 80, b.opaque("keen::FactionType", 1)},
                {"pathLength", 84, "keen::float"},
                {"reachableState", 88, b.opaque("keen::ecs::TargetReachableState", 1)},
                {"distanceToTarget", 92, "keen::float"},
                {"enemyValue", 96, "keen::float"},
                {"targetId", 100, "keen::ecs::EntityId"},
                {"aggro", 104, "keen::float"},
                {"parameterStates", 108, b.opaque("keen::StaticArray<keen::ecs::TargetSelectionParameterState,11>", 44)},
                {"targetPriority", 152, "keen::float"},
                {"damageDealtState", 160, damage},
                {"damageDealtToMeState", 224, damage},
                {"damageTakenState", 288, damage},
                {"healedState", 352, damage},
                {"lastCommitmentGain", 416, "keen::Time"},
                {"flags", 424, b.opaque("keen::ecs::AggroTargetFlagMask", 1)}}});
    b.add(Node{"keen::StaticArray<keen::ecs::AggroTarget,6>", KILN_TYPE_STATIC_ARRAY, 2592, "keen::ecs::AggroTarget", {}});
    b.add(Node{"keen::ecs::DynamicAggro", KILN_TYPE_STRUCT, 2848, "keen::ecs::Component",
               {{"targets", 0, "keen::StaticArray<keen::ecs::AggroTarget,6>"},
                {"pathQueries", 2592, "keen::StaticArray<keen::ecs::AggroTargetPathQuery,6>"},
                {"nextAllowedTargetChangeTime", 2832, "keen::Time"},
                {"allowTargetSwitches", 2840, "keen::bool"}}});
    return b;
}

// server 27054986
inline Build new_build() {
    Build b;
    scalars(b);
    selected_targets(b);
    path_query(b);
    const std::string pools = b.opaque("keen::StaticArray<keen::ecs::AggroPoolData,3>", 48);
    const std::string damage = b.opaque("keen::ecs::AggroDamageStateArray", 64);
    b.add(Node{"keen::ecs::AggroTarget", KILN_TYPE_STRUCT, 424, "",
               {{"aggroPools", 0, pools},
                {"state", 48, b.opaque("keen::ecs::AggroTargetState", 1)},
                {"entityId", 52, "keen::ecs::EntityId"},
                {"lastLineOfSightQueryTime", 56, "keen::Time"},
                {"lineOfSightState", 64, b.opaque("keen::ecs::LineOfSightState", 1)},
                {"lastStateChangeTime", 72, "keen::Time"},
                {"pathLength", 80, "keen::float"},
                {"reachableState", 84, b.opaque("keen::ecs::TargetReachableState", 1)},
                {"distanceToTarget", 88, "keen::float"},
                {"enemyValue", 92, "keen::float"},
                {"currentTargetId", 96, "keen::ecs::EntityId"},
                {"aggro", 100, "keen::float"},
                {"parameterStates", 104, b.opaque("keen::StaticArray<keen::ecs::TargetSelectionParameterState,11>", 44)},
                {"targetPriority", 148, "keen::float"},
                {"damageDealtState", 152, damage},
                {"damageDealtToMeState", 216, damage},
                {"damageTakenState", 280, damage},
                {"healedState", 344, damage},
                {"lastCommitmentGain", 408, "keen::Time"},
                {"flags", 416, b.opaque("keen::ecs::AggroTargetFlagMask", 1)}}});
    b.add(Node{"keen::StaticArray<keen::ecs::AggroTarget,6>", KILN_TYPE_STATIC_ARRAY, 2544, "keen::ecs::AggroTarget", {}});
    b.add(Node{"keen::ecs::DynamicAggro", KILN_TYPE_STRUCT, 2800, "keen::ecs::Component",
               {{"targets", 0, "keen::StaticArray<keen::ecs::AggroTarget,6>"},
                {"pathQueries", 2544, "keen::StaticArray<keen::ecs::AggroTargetPathQuery,6>"},
                {"nextAllowedTargetChangeTime", 2784, "keen::Time"},
                {"allowTargetSwitches", 2792, "keen::bool"}}});
    return b;
}

// ---- the fake kiln.types over one Build (a KilnType* is its Node's address) ----
inline Build* g_served = nullptr;
inline KilnTypesApi g_table{};
inline const Node* node(const KilnType* t) { return reinterpret_cast<const Node*>(t); }
inline const KilnType* handle(const std::string& name) {
    if (!g_served) return nullptr;
    const Node* n = g_served->find(name);
    return reinterpret_cast<const KilnType*>(n);
}
inline const KilnType* KILN_CALL by_name(KilnStr name) { return handle(std::string(name.ptr, name.len)); }
inline KilnResult KILN_CALL info(const KilnType* t, KilnTypeInfo* out) {
    if (!t || !out || out->size < sizeof(KilnTypeInfo)) return KILN_ERR_INVALID_ARGUMENT;
    const Node& n = *node(t);
    *out = KilnTypeInfo{};
    out->size = sizeof *out;
    out->qualified_name = KilnStr{n.name.data(), n.name.size()};
    out->name = out->qualified_name;
    out->type_size = n.size;
    out->kind = n.kind;
    out->field_count = static_cast<uint32_t>(n.fields.size());
    out->inner = n.inner.empty() ? nullptr : handle(n.inner);
    return KILN_OK;
}
inline KilnResult KILN_CALL field(const KilnType* t, uint32_t i, KilnTypeField* out) {
    if (!t || !out) return KILN_ERR_INVALID_ARGUMENT;
    const Node& n = *node(t);
    if (i >= n.fields.size()) return KILN_ERR_NOT_FOUND;
    const auto& f = n.fields[i];
    out->name = KilnStr{f.name.data(), f.name.size()};
    out->type = handle(f.type);
    out->offset = f.offset;
    return KILN_OK;
}
inline const KilnTypesApi* serve(Build& b) {
    g_served = &b;
    g_table = KilnTypesApi{};
    g_table.header = {sizeof(KilnTypesApi), KILN_TYPES_VERSION};
    g_table.type_by_name = &by_name;
    g_table.type_info = &info;
    g_table.type_field = &field;
    return &g_table;
}

}  // namespace aibuilds
