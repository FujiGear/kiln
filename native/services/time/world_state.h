// SPDX-License-Identifier: MIT
// gate: binder worldState (the hub of the Gate's worldState kind: dispatch to the services' parts; no game memory here)
//
// The Gate's worldState kind (schema/registry/worldState.json, lane G9; docs/kiln/services/worldstate.md). The Gate takes
// one binder kind per registry name, and worldState's fields are served by several services: kiln-time.dll registers the
// kind with every field the schema has (gate_schema.g.h) and publishes kiln.internal.worldstate (include/kiln_worldstate.h);
// each service attaches the part it serves (kiln.time its own clock and weather, kiln.settings the world settings,
// kiln.knowledge the flame level). Portable C++20: the host tests (world_state_test.cpp) drive it with fakes and the real
// Gate core.
#pragma once
#include <cstdint>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "include/kiln_worldstate.h"
#include "../../core/src/gate_actions.h"

namespace kiln::worldstate {

class Hub {
public:
    Hub();
    Hub(const Hub&) = delete;
    Hub& operator=(const Hub&) = delete;

    // Registers the worldState kind with the Gate (once; gate: this build's kiln.internal.gate, actions: its
    // kiln.internal.gate.actions (the catalog and records of spawn/destroy/build/terrain; NULL: the calls still run),
    // service: kiln-time's owner). KILN_ERR_UNAVAILABLE: no Gate or another layout (the kind is then not there; parts
    // still attach).
    KilnResult start(const KilnGateInternalApi* gate, const KilnGateActionsInternalApi* actions, KilnOwner service);
    bool started() const { return kind_ != 0; }

    // kiln.internal.worldstate v1
    KilnResult attach(KilnOwner service, const KilnWorldStatePart* part, KilnHandle* out);
    KilnResult detach(KilnOwner service, KilnHandle part);
    uint32_t field(std::string_view name) const;  // index + 1; 0: no such field
    KilnResult note(KilnOwner owner, uint32_t field, const KilnContentValue* before, const KilnContentValue* after,
                    uint32_t kind, KilnStr source);
    KilnResult foreign(uint32_t field, const KilnContentValue* now, KilnStr who);
    KilnResult complete(uint64_t ticket, const KilnGateResult* r);
    KilnResult noted(KilnOwner owner, uint32_t field, KilnStr arguments, KilnStr receipt, KilnStr source);
    KilnResult action_done(uint64_t ticket, uint32_t field, KilnOwner owner, uint32_t outcome, KilnStr receipt, KilnStr reason);

    // what the Gate gets (tests read it)
    const KilnGateKindDesc& desc() const { return desc_; }
    uint32_t field_count() const { return static_cast<uint32_t>(fields_.size()); }
    std::string_view field_name(uint32_t index) const;  // index (0-based)
    uint32_t gate_field(uint32_t index) const { return first_ ? first_ + index : 0; }  // the Gate's handle
    // the service a field's part comes from (refusals say who is not loaded): "kiln.settings", "kiln.knowledge",
    // "kiln.spawn", "kiln.build", "kiln.time"
    static std::string_view service_of(std::string_view field);

    // the kind's callbacks (user = the hub)
    static KilnResult KILN_CALL resolve_key(void* user, KilnStr text, KilnGateKey* out);
    static KilnResult KILN_CALL format_key(void* user, const KilnGateKey* key, char* buf, size_t cap, size_t* out_len);
    static int32_t KILN_CALL key_alive(void* user, const KilnGateKey* key);
    static KilnResult KILN_CALL read(void* user, const KilnGateKey* key, uint32_t field, KilnContentValue* out);
    static KilnResult KILN_CALL write(void* user, const KilnGateKey* key, const KilnGateBindWrite* w, KilnGateResult* out);
    static KilnResult KILN_CALL persist_key(void* user, const KilnGateKey* key, char* buf, size_t cap, size_t* out_len);
    static KilnResult KILN_CALL match_key(void* user, KilnStr persisted, KilnGateKey* out);
    static KilnResult KILN_CALL action(void* user, const KilnGateKey* key, const KilnGateBindWrite* w, KilnGateResult* out);

private:
    struct Slot {
        uint32_t part = 0;  // index + 1 in parts_ (0: unserved)
        uint32_t id = 0;    // the part's own id
    };
    struct PartRec {
        KilnOwner service = 0;
        KilnHandle handle = 0;
        KilnWorldStatePart p{};
        std::string prefix, label;
        bool alive = false;
    };
    bool part_of(uint32_t field, KilnWorldStatePart* out, uint32_t* id, std::string* label) const;
    void serve(uint32_t index, bool served);
    static void on_action(void* user, kiln::gate::actions::Call& c);
    uint32_t action_index(uint32_t field) const;  // field: index + 1; the action's table index, or UINT32_MAX
    KilnOwner caller_or_service(KilnOwner owner, uint32_t index) const;  // owner 0: the serving part's service

    mutable std::shared_mutex mu_;  // slots_ and parts_; never held across a part's or the Gate's call
    std::vector<KilnGateFieldDesc> fields_;
    std::vector<Slot> slots_;
    std::vector<PartRec> parts_;
    KilnHandle next_handle_ = 1;
    const KilnGateInternalApi* gate_ = nullptr;
    KilnOwner service_ = 0;
    uint32_t kind_ = 0, first_ = 0;
    KilnGateKindDesc desc_{};
    kiln::gate::actions::Table actions_;
};

// kiln-time's one hub and its published table
Hub& hub();
const KilnWorldStateApi* table();

}  // namespace kiln::worldstate
