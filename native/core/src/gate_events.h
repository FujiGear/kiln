/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): one event kind of the Gate (lane G10; DESIGN 4.3, owner
 * decision D4) for a service whose handlers or callers change a per-cast value: an Impact instance's variables before its
 * first run, a decision's answer, a tool's wear per use, a pacing wait, a replication message.
 *
 * Events stay events. A handler's write enters the Gate as event_write(owner, event_context, field, value) from inside
 * the event's own dispatch: the Gate counts it per (event field, mod), with who overrode whom inside one dispatch (the
 * report's events[], the Conflicts page's "which mods touch which kind of event"), and never keeps a record per cast. The
 * service applies the value as it did before the Gate (its numbers and order stay today's: D5): this kind's binder only
 * checks that the write comes from inside the running dispatch (KILN_ERR_WRONG_THREAD otherwise) and accepts it.
 *
 *   kiln::gate::events::Kind k("event:ImpactStarting", {{"cancel", KILN_REGISTRY_TYPE_BOOL}, {"variable", ...}});
 *   k.attach(api, service_owner);                       // on_ready: register with kiln.internal.gate
 *   { kiln::gate::events::Dispatch d(k, events, bytes); // while the listener / handlers run
 *     ... k.write(owner, 0, value, &events[i]) ... }    // or the managed side's event_write with the same context
 *
 * Refs: "event:<Kind>[event].<field>" (the core's key form of KILN_GATE_KEY_EVENT). Threads: attach on any thread;
 * Dispatch and write on the thread that dispatches (the world's thread).
 */
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "gate_internal.h"
#include "services/kiln_registry.h"

namespace kiln::gate::events {

struct FieldSpec {
    const char* name;
    uint32_t type;  // KILN_REGISTRY_TYPE_*
};

class Kind {
public:
    Kind(const char* registry, std::initializer_list<FieldSpec> fields) : registry_(registry) {
        for (const FieldSpec& f : fields) {
            KilnGateFieldDesc d{};
            d.name = KilnStr{f.name, std::strlen(f.name)};
            d.type = f.type;
            d.applies = KILN_REGISTRY_APPLIES_NOW;
            d.cadence = KILN_GATE_CADENCE_DEFAULT;
            d.save = KILN_GATE_SAVE_SESSION;
            d.mapping = KILN_REGISTRY_MAPPED;
            d.min = 1, d.max = 0;
            descs_.push_back(d);
        }
        desc_.size = sizeof desc_;
        desc_.space = KILN_GATE_SPACE_EVENT;
        desc_.registry = KilnStr{registry_.data(), registry_.size()};
        desc_.fields = descs_.data();
        desc_.field_count = static_cast<uint32_t>(descs_.size());
        desc_.key_kind = KILN_GATE_KEY_EVENT;
        desc_.world_kind = KILN_WORLD_SERVER;
        desc_.side = KILN_SIDE_SERVER;
        desc_.flags = KILN_GATE_KIND_NO_SAVE;
        desc_.user = this;
        desc_.resolve_key = [](void*, KilnStr t, KilnGateKey* out) -> KilnResult {
            if (std::string(t.ptr ? t.ptr : "", t.len) != "event") return KILN_ERR_NOT_FOUND;
            *out = KilnGateKey{sizeof(KilnGateKey), KILN_GATE_KEY_EVENT, 0, 0};
            return KILN_OK;
        };
        desc_.key_alive = [](void*, const KilnGateKey*) -> int32_t { return 1; };
        desc_.read = [](void*, const KilnGateKey*, uint32_t, KilnContentValue*) -> KilnResult { return KILN_ERR_UNAVAILABLE; };
        desc_.write = &s_write;
    }
    Kind(const Kind&) = delete;
    Kind& operator=(const Kind&) = delete;

    // after on_ready: the kind with kiln.internal.gate (tables of another build are refused) and kiln.gate's event_write
    bool attach(const KilnGateInternalApi* internal, const KilnGateApi* gate, KilnOwner service) {
        if (!internal || internal->header.version != KILN_GATE_INTERNAL_VERSION || internal->kind_desc_size != sizeof(KilnGateKindDesc) ||
            internal->bind_write_size != sizeof(KilnGateBindWrite) || !gate || gate->header.size < sizeof(KilnGateApi))
            return false;
        if (internal->register_kind(service, &desc_, &kind_, &first_) != KILN_OK) return false;
        gate_ = gate;
        return true;
    }
    bool attached() const { return first_ != 0; }
    uint32_t field(uint32_t i) const { return first_ && i < descs_.size() ? first_ + i : 0; }
    const std::string& registry() const { return registry_; }

    // a handler's (or a caller's) write of field i inside the running dispatch, owned by `owner`, with the event's own
    // context (one per cast). True when the Gate counted it; the caller applies the value as before either way.
    bool write(KilnOwner owner, uint32_t i, const KilnContentValue& v, const void* context) {
        if (!gate_ || !owner || !field(i) || !context) return false;
        return gate_->event_write(owner, context, field(i), &v) == KILN_OK;
    }
    uint64_t accepted() const { return accepted_.load(std::memory_order_relaxed); }
    uint64_t refused() const { return refused_.load(std::memory_order_relaxed); }

    // the running dispatch: event contexts inside [base, base + bytes) are its casts
    void begin(const void* base, size_t bytes) {
        bytes_.store(bytes, std::memory_order_relaxed);
        base_.store(base, std::memory_order_release);
    }
    void end() {
        base_.store(nullptr, std::memory_order_release);
        bytes_.store(0, std::memory_order_relaxed);
    }

private:
    static KilnResult KILN_CALL s_write(void* u, const KilnGateKey*, const KilnGateBindWrite* w, KilnGateResult* out) {
        auto* k = static_cast<Kind*>(u);
        if (!w || w->bind != KILN_GATE_BIND_EVENT) {
            if (out) {
                out->outcome = KILN_GATE_REFUSED;
                std::snprintf(out->reason, sizeof out->reason, "gate:wrong_thread: %s is written from inside its dispatch", k->registry_.c_str());
            }
            return KILN_OK;
        }
        const auto* base = static_cast<const uint8_t*>(k->base_.load(std::memory_order_acquire));
        const auto* at = static_cast<const uint8_t*>(w->event_context);
        if (!base || at < base || at >= base + k->bytes_.load(std::memory_order_relaxed)) {
            k->refused_.fetch_add(1, std::memory_order_relaxed);
            return KILN_ERR_WRONG_THREAD;  // not inside this event's dispatch
        }
        k->accepted_.fetch_add(1, std::memory_order_relaxed);
        return KILN_OK;  // accepted: the service applies the value as before (D5)
    }

    std::string registry_;
    std::vector<KilnGateFieldDesc> descs_;
    KilnGateKindDesc desc_{};
    const KilnGateApi* gate_ = nullptr;
    uint32_t kind_ = 0, first_ = 0;
    std::atomic<const void*> base_{nullptr};
    std::atomic<size_t> bytes_{0};
    std::atomic<uint64_t> accepted_{0}, refused_{0};
};

// RAII: the running dispatch of a kind
class Dispatch {
public:
    Dispatch(Kind& k, const void* base, size_t bytes) : k_(k) { k_.begin(base, bytes); }
    ~Dispatch() { k_.end(); }
    Dispatch(const Dispatch&) = delete;
    Dispatch& operator=(const Dispatch&) = delete;

private:
    Kind& k_;
};

}  // namespace kiln::gate::events
