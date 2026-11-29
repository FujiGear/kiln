// SPDX-License-Identifier: MIT
// gate: binder creatureState (the old APIs' reports to the Gate from the services beside kiln.combat)
//
// What a service that keeps an old API tells the Gate about creatureState (lane G7, docs/kiln/services/gate.md "Binders"):
//  - once(): a value the old API wrote itself, at once as before (CreatureRef.Level, Attributes.Set, ...), journaled under the
//    calling mod's owner (kiln.internal.gate note, a ONCE row). keep: the service reverts it itself on the mod's removal
//    (kiln.creatures' owner layers), so the Gate only reports it (removal KEEP);
//  - noted(): an action the old API performed itself (a routine assigned, a control lease taken, a survivor request),
//    counted per (action, mod) in the Gate's action records and Conflicts (kiln.internal.gate.actions record, NOTED),
//    never journaled, never reverted, nothing queued (G10's actions freeze, rule 4).
// Header-only for any kiln/services DLL: everything is resolved lazily through the DLL's KilnApi (the kind registers in
// kiln.combat, which may load later), and a missing Gate makes both calls no-ops. Tick thread (where the old APIs run);
// the resolution is under a leaf mutex, no Gate call is made while it is held.
#pragma once
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "../../core/src/gate_actions.h"
#include "../../core/src/gate_internal.h"
#include "services/kiln_gate.h"
#include "services/kiln_world.h"

namespace kc::gatenote {

class Notes {
public:
    void init(const KilnApi* api, KilnOwner self) { api_ = api, self_ = self; }

    // the entity's creatureState key now (a = id, b = its generation); false: no entity, or no kiln.world to ask
    bool key(KilnEntity e, KilnGateKey* out) {
        if (!e || !resolve()) return false;
        if (!world_) world_table();  // kiln.world may load after this service: asked again until it is there
        if (!world_) return false;
        KilnObjectRef ref{};
        ref.size = sizeof ref;
        if (world_->entity_open(self_, 1, KILN_WORLD_SERVER, 0, e, &ref) != KILN_OK) return false;
        *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_ENTITY, e, ref.generation};
        return true;
    }

    // a value an old API wrote itself (before -> after), under `owner`; keep: the service reverts it itself
    void once(KilnOwner owner, std::string_view field, KilnEntity e, const KilnContentValue& before, const KilnContentValue& after,
              const char* source, bool keep) {
        if (!owner || owner == self_) return;
        const uint32_t f = handle(field);
        KilnGateKey k{};
        if (!f || !key(e, &k) || !internal_ || !internal_->note) return;
        if (internal_->note(owner, f, &k, &before, &after, KILN_GATE_ONCE, KilnStr{source, std::strlen(source)}) != KILN_OK) return;
        if (keep && gate_ && gate_->set_removal) gate_->set_removal(owner, f, &k, KILN_GATE_REMOVAL_KEEP);
    }

    // an action an old API performed itself, under `owner` (counted, never journaled)
    void noted(KilnOwner owner, std::string_view action, KilnEntity e, std::string_view args, std::string_view receipt,
               const char* source, uint32_t outcome = KILN_GATE_APPLIED, std::string_view reason = "") {
        if (!owner || owner == self_) return;
        const uint32_t f = handle(action);
        KilnGateKey k{};
        if (!f || !key(e, &k) || !actions_ || !actions_->record) return;
        KilnGateActionRecord r{};
        r.size = sizeof r;
        r.field = f;
        r.owner = owner;
        r.key = k;
        r.step = 0;  // the store stamps its own time; the step is the binder's (the old API runs outside the turn)
        r.outcome = outcome;
        r.flags = KILN_GATE_ACTION_NOTED;
        r.arguments = KilnStr{args.data(), args.size()};
        r.receipt = KilnStr{receipt.data(), receipt.size()};
        r.reason = KilnStr{reason.data(), reason.size()};
        r.source = KilnStr{source, std::strlen(source)};
        actions_->record(&r);
    }

    // the handle of creatureState.<name> (0: no such field, or the kind is not registered yet)
    uint32_t handle(std::string_view name) {
        if (!resolve() || !gate_) return 0;
        std::lock_guard l(mu_);
        auto it = handles_.find(std::string(name));
        if (it != handles_.end()) return it->second;
        const std::string ref = "creatureState." + std::string(name);
        KilnGateField fd{};
        fd.size = sizeof fd;
        KilnGateKey k{};
        if (gate_->resolve(KilnStr{ref.data(), ref.size()}, &fd, &k) != KILN_OK || !fd.id) return 0;  // retried later
        handles_[std::string(name)] = fd.id;
        return fd.id;
    }

private:
    bool resolve() {
        if (gate_) return true;
        if (!api_) return false;
        std::lock_guard l(mu_);
        if (gate_) return true;
        auto svc = [&](const char* n, uint32_t v) { return api_->service(KilnStr{n, std::strlen(n)}, v); };
        const auto* g = static_cast<const KilnGateApi*>(svc(KILN_GATE_SERVICE, KILN_GATE_VERSION));
        const auto* in = static_cast<const KilnGateInternalApi*>(svc(KILN_GATE_INTERNAL_SERVICE, KILN_GATE_INTERNAL_VERSION));
        const auto* ac = static_cast<const KilnGateActionsInternalApi*>(svc(KILN_GATE_ACTIONS_INTERNAL_SERVICE, KILN_GATE_ACTIONS_INTERNAL_VERSION));
        if (!g || g->header.size < offsetof(KilnGateApi, set_removal) + sizeof(void*)) return false;
        internal_ = in && in->header.version == KILN_GATE_INTERNAL_VERSION &&
                            in->header.size >= offsetof(KilnGateInternalApi, note) + sizeof(void*)
                        ? in
                        : nullptr;
        actions_ = ac && ac->header.version == KILN_GATE_ACTIONS_INTERNAL_VERSION && ac->record_size == sizeof(KilnGateActionRecord)
                       ? ac
                       : nullptr;
        world_table();
        gate_ = g;
        return true;
    }
    void world_table() {
        const auto* w = api_ ? static_cast<const KilnWorldApi*>(api_->service(KilnStr{KILN_WORLD_SERVICE, std::strlen(KILN_WORLD_SERVICE)}, 4)) : nullptr;
        world_ = w && w->header.size >= offsetof(KilnWorldApi, entity_open) + sizeof(void*) && w->entity_open ? w : nullptr;
    }

    const KilnApi* api_ = nullptr;
    KilnOwner self_ = 0;
    const KilnGateApi* gate_ = nullptr;
    const KilnGateInternalApi* internal_ = nullptr;
    const KilnGateActionsInternalApi* actions_ = nullptr;
    const KilnWorldApi* world_ = nullptr;
    std::mutex mu_;
    std::unordered_map<std::string, uint32_t> handles_;
};

}  // namespace kc::gatenote
