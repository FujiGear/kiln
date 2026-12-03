// SPDX-License-Identifier: MIT
// gate: binder event (named actor layouts used by the abilities binder's state reader and held-sequence writer)
#pragma once
#include "item_use.h"

namespace kab::sequence {
struct State {
    int64_t runtime = -1;
    uint32_t runtime_size = 0;
    int64_t seq = -1, time = -1, call = -1;
    uint32_t minimum = 0;
    const char* why = "the actor sequence runtime layout is missing";
    bool ok() const { return !why; }
};
inline bool field(const KilnTypesApi* types, const char* path, uint32_t width, uint32_t limit, int64_t* out) {
    uint32_t size = 0;
    const int64_t at = use::field_path(types, "keen::ecs::Actor", path, &size);
    if (at < 0 || (width && width != size) || static_cast<uint64_t>(at) + size > limit) return false;
    *out = at;
    return true;
}
// The hold reads only sequenceId / triggerTime. Do not require the state reader's callIndex for it.
inline State identity(const KilnTypesApi* types) {
    State s;
    if (!types || !types->type_by_name || !types->type_info || !types->type_field) return s;
    s.minimum = kiln::game_enum::type_size(types, "keen::ecs::BaseActor");
    if (!s.minimum || s.minimum > (1u << 20)) return s;
    s.runtime = use::field_path(types, "keen::ecs::Actor", "sequenceRuntimeId", &s.runtime_size);
    if (s.runtime < 0 || !s.runtime_size || static_cast<uint64_t>(s.runtime) + s.runtime_size > s.minimum ||
        !field(types, "sequenceRuntimeId.sequenceId", sizeof(uint32_t), s.minimum, &s.seq) ||
        !field(types, "sequenceRuntimeId.triggerTime", sizeof(int64_t), s.minimum, &s.time)) return s;
    if (s.seq < s.runtime || s.seq + int64_t(sizeof(uint32_t)) > s.runtime + s.runtime_size ||
        s.time < s.runtime || s.time + int64_t(sizeof(int64_t)) > s.runtime + s.runtime_size) return s;
    s.why = nullptr;
    return s;
}
inline State resolve_state(const KilnTypesApi* types) {
    State s = identity(types);
    if (!s.ok()) return s;
    if (!field(types, "sequenceRuntimeId.callIndex", sizeof(uint8_t), s.minimum, &s.call) ||
        s.call < s.runtime || s.call >= s.runtime + s.runtime_size) s.why = "Actor.sequenceRuntimeId.callIndex is missing or invalid";
    return s;
}
struct Hold {
    State id;
    int64_t sub = -1, time = -1, play = -1, set = -1;
    const char* why = "the actor playback layout is missing or invalid";
    bool ok() const { return !why; }
};
inline Hold resolve_hold(const KilnTypesApi* types) {
    Hold h;
    h.id = identity(types);
    if (!h.id.ok()) { h.why = h.id.why; return h; }
    if (!field(types, "currentAction.playbackContext.subSequenceId", sizeof(uint8_t), h.id.minimum, &h.sub) ||
        !field(types, "currentAction.playbackContext.currentTime", sizeof(int64_t), h.id.minimum, &h.time) ||
        !field(types, "currentAction.playbackContext.state", sizeof(uint8_t), h.id.minimum, &h.play) ||
        !field(types, "currentAction.playbackContext.setStateMask", sizeof(uint64_t), h.id.minimum, &h.set)) return h;
    h.why = nullptr;
    return h;
}
}  // namespace kab::sequence
