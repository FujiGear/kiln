// SPDX-License-Identifier: MIT
// Queue policy and safe slot resolution are host-testable; all native calls are injected guarded operations.
#include "pins_watch.h"
#include "events.h"
#include "text.h"
#include <cstdio>

namespace kmk::pins {
namespace {
struct Completion { KilnPinDoneFn fn; const KilnPinResult* result; void* user; };
void invoke_done(void* p) { const auto& c = *static_cast<Completion*>(p); c.fn(c.result, c.user); }
KilnPinResult receipt(uint64_t ticket, uint32_t status, const char* why) {
    KilnPinResult r{}; r.size = sizeof r; r.status = status; r.ticket = ticket; r.pin = absent();
    std::snprintf(r.reason, sizeof r.reason, "%s", why); return r;
}
}
void Watch::writes_enabled(bool enabled) {
    std::lock_guard lock(mu_);
    writes_ = enabled && access_.create && access_.remove && access_.pool && access_.bitmap;
}
KilnResult Watch::create(KilnOwner owner, const KilnPin* spec, KilnPinDoneFn done, void* user, uint64_t* ticket) {
    if (ticket) *ticket = 0;
    if (!spec) { std::lock_guard lock(mu_); return writes_ ? KILN_ERR_INVALID_ARGUMENT : KILN_ERR_UNAVAILABLE; }
    return enqueue(owner, spec, 0, done, user, ticket);
}
KilnResult Watch::remove(KilnOwner owner, uint64_t id, KilnPinDoneFn done, void* user, uint64_t* ticket) {
    return enqueue(owner, nullptr, id, done, user, ticket);
}
KilnResult Watch::enqueue(KilnOwner owner, const KilnPin* spec, uint64_t id, KilnPinDoneFn done, void* user, uint64_t* ticket) {
    if (ticket) *ticket = 0;
    {
        std::lock_guard lock(mu_);
        if (!client_ || !sites_ || !writes_ || !events_ || !ready_) return KILN_ERR_UNAVAILABLE;
    }
    if (!ticket || !owner || !done) return KILN_ERR_INVALID_ARGUMENT;
    if (!alive(owner)) return KILN_ERR_REVOKED;
    if (spec) {
        // Coordinates are already int64 32.32: every representable value is finite and in range; no lossy conversion.
        if (spec->size < sizeof *spec || spec->id || spec->reserved || spec->reserved2 || spec->colour > KILN_PIN_BLACK ||
            text_problem(spec->name, spec->name_len, sizeof spec->name, true)) return KILN_ERR_INVALID_ARGUMENT;
        const int type = access_.type ? access_.type(access_.user, spec->type) : -1;
        if (type == 0 || (type < 0 && !spec->type)) return KILN_ERR_INVALID_ARGUMENT;
    }
    Op op{}; op.owner = owner; op.creating = spec != nullptr; op.done = done; op.user = user;
    std::lock_guard lock(mu_);
    if (!alive(owner)) return KILN_ERR_REVOKED;
    if (!ready_ || !writes_ || !events_) return KILN_ERR_UNAVAILABLE;
    if (spec) {
        op.pin = *spec; op.pin.size = sizeof(KilnPin);
        std::memset(op.pin.name + op.pin.name_len, 0, sizeof op.pin.name - op.pin.name_len);
    } else {
        const auto& rows = diff_.rows();
        const auto it = std::find_if(rows.begin(), rows.end(), [id](const auto& row) { return row.pin.id == id; });
        if (it == rows.end()) return KILN_ERR_NOT_FOUND;  // no arbitrary public integer becomes a native pool slot
        op.pin = it->pin; op.slot = it->slot;
    }
    // Backpressure is independent of the engine's live-pin limit: no producer can grow the backlog indefinitely.
    if (queue_.size() >= 1024) return KILN_ERR_BUFFER_TOO_SMALL;
    if (next_ticket_ == UINT64_MAX) return KILN_ERR_INTERNAL;
    op.epoch = diff_.epoch(); op.registry = registry_; op.ticket = ++next_ticket_;
    queue_.push_back(op); *ticket = op.ticket; return KILN_OK;
}
KilnPinResult Watch::execute(const Op& op, uint64_t session) {
    uintptr_t registry = 0; uint64_t before_count = 0;
    {
        std::lock_guard lock(mu_);
        sample_locked(session);
        if (op.cancelled || !ready_ || op.epoch != diff_.epoch() || op.registry != registry_)
            return receipt(op.ticket, KILN_PIN_CANCELLED, "the pin request's character/session is no longer current");
        registry = registry_; before_count = diff_.rows().size();
        if (!op.creating) {
            const auto& rows = diff_.rows();
            const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.pin.id == op.pin.id; });
            if (it == rows.end() || it->slot != op.slot || !same_payload(it->pin, op.pin))
                return receipt(op.ticket, KILN_PIN_NOT_FOUND, "the pin id is stale or its native slot was reused");
        }
    }
    if (!op.creating) {
        Pool pool{}; Node node{};
        const int live = access_.pool(access_.user, registry, &pool) ? slot_node(pool, op.slot,
            [&](uintptr_t at, uint64_t* bits) { return access_.bitmap(access_.user, at, bits); },
            [&](uintptr_t at, Node* n) { return access_.node(access_.user, at, n); }, &node) : -1;
        if (live < 0) return receipt(op.ticket, KILN_PIN_GAME_REFUSED, "the native slot could not be validated safely");
        if (!live || !same_payload(node_pin(node), op.pin))
            return receipt(op.ticket, KILN_PIN_NOT_FOUND, "the native slot is out of range, unoccupied or has a different payload");
        if (!alive(op.owner)) return receipt(op.ticket, KILN_PIN_CANCELLED, "the owner retired before execution");
        if (!access_.remove(access_.user, registry, op.slot)) {
            lost("native pin removal faulted; outcome may be unknown");
            auto r = receipt(op.ticket, KILN_PIN_GAME_REFUSED, "native pin removal faulted; outcome may be unknown");
            r.native_result = UINT32_MAX; return r;
        }
        std::lock_guard lock(mu_); sample_locked(session);
        const auto& rows = diff_.rows();
        if (!ready_ || std::any_of(rows.begin(), rows.end(), [&](const auto& row) { return row.pin.id == op.pin.id; }))
            return receipt(op.ticket, KILN_PIN_GAME_REFUSED, "native pin removal could not be confirmed");
        auto r = receipt(op.ticket, KILN_PIN_ACCEPTED, ""); r.pin = op.pin; return r;
    }
    if (!alive(op.owner)) return receipt(op.ticket, KILN_PIN_CANCELLED, "the owner retired before execution");
    uint32_t native = UINT32_MAX;
    if (!access_.create(access_.user, registry, &op.pin, &native)) {
        lost("native pin creation faulted; outcome may be unknown");
        auto r = receipt(op.ticket, KILN_PIN_GAME_REFUSED, "native pin creation faulted; outcome may be unknown");
        r.native_result = UINT32_MAX; return r;
    }
    if (native) {
        auto r = receipt(op.ticket, native == 0x27 ? KILN_PIN_FULL : KILN_PIN_GAME_REFUSED,
                         native == 0x27 ? "the game's pin list is full (1024)" : "the game refused personal-pin creation");
        r.native_result = native; return r;
    }
    Header header{}; Node tail{};
    if (!access_.header(access_.user, registry, &header) || header.count != before_count + 1 || !header.tail ||
        !access_.node(access_.user, header.tail, &tail) || tail.slot >= kCapacity || tail.name_len > sizeof tail.name ||
        tail.colour > KILN_PIN_BLACK || !same_payload(node_pin(tail), op.pin)) {
        lost("the game accepted the pin but its new tail could not be identified safely");
        return receipt(op.ticket, KILN_PIN_GAME_REFUSED, "the game accepted the pin but its new tail could not be identified safely; it may already exist");
    }
    std::lock_guard lock(mu_); sample_locked(session);
    const auto& rows = diff_.rows();
    const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.slot == tail.slot && same_payload(row.pin, op.pin); });
    if (!ready_ || it == rows.end()) return receipt(op.ticket, KILN_PIN_GAME_REFUSED, "the game accepted the pin but the copied snapshot is unavailable");
    // Reconciliation already assigned its identity and queued exactly one ADDED for Post. A later Post will not add it again.
    auto r = receipt(op.ticket, KILN_PIN_ACCEPTED, ""); r.pin = it->pin; return r;
}
void Watch::drain(uint64_t session) {
    std::vector<Op> batch; batch.reserve(16);
    std::vector<std::pair<Op, KilnPinResult>> completed; completed.reserve(16);
    {
        std::lock_guard lock(mu_);
        if (!writes_ || !events_ || queue_.empty()) return;
        sample_locked(session);
        for (size_t i = 0; i < 16 && !queue_.empty(); ++i) { batch.push_back(queue_.front()); queue_.pop_front(); }
    }
    for (const auto& op : batch) {
        if (!alive(op.owner)) continue;  // revocation drops pending work AND its callback
        completed.emplace_back(op, execute(op, session));
    }
    for (const auto& [op, result] : completed) {
        if (!alive(op.owner)) continue;
        Completion call{op.done, &result, op.user}; guarded_call(&invoke_done, &call);
    }
}
}  // namespace kmk::pins
