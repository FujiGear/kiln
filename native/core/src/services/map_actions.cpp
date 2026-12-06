// SPDX-License-Identifier: MIT
#include "map_actions_registry.h"
#include "../api.h"
#include "../guard.h"
#include "../registry.h"
#include "../tick.h"
#include "service.h"
namespace kiln::map_actions {
namespace {
Registry registry;
KilnResult KILN_CALL set(KilnOwner owner, const KilnMapActionSpec* s, KilnMapActionFn fn, void* user) {
    try {
        if (!owner) return KILN_ERR_INVALID_ARGUMENT;
        if (!reg::owner_alive(owner)) return KILN_ERR_REVOKED;
        const auto rc = registry.set(owner, reg::owner_name(owner), s, fn, user);
        if (!reg::owner_alive(owner)) { registry.retire(owner); return KILN_ERR_REVOKED; }
        return rc;
    } catch (...) { return KILN_ERR_INTERNAL; }
}
KilnResult KILN_CALL remove(KilnOwner owner, KilnStr id) {
    try {
        if (!owner) return KILN_ERR_INVALID_ARGUMENT;
        if (!reg::owner_alive(owner)) return KILN_ERR_REVOKED;
        return registry.remove(owner, id);
    } catch (...) { return KILN_ERR_INTERNAL; }
}
KilnResult KILN_CALL visit(KilnMapActionVisitFn fn, void* user, uint64_t* revision) {
    if (!revision) return KILN_ERR_INVALID_ARGUMENT;
    try {
        auto entries = registry.snapshot(revision);
        for (const auto& e : entries) if (fn) {
            KilnMapActionDeclaration d{sizeof d, e->hold, e->owner, str(e->owner_id), str(e->id), str(e->name)};
            struct Call { KilnMapActionVisitFn fn; const KilnMapActionDeclaration* d; void* user; } c{fn, &d, user};
            unsigned long code = 0;
            if (!guard::task([](void* p) { auto& c = *static_cast<Call*>(p); c.fn(c.d, c.user); }, &c, &code)) return KILN_ERR_INTERNAL;
        }
        return KILN_OK;
    } catch (...) { return KILN_ERR_INTERNAL; }
}
KilnResult KILN_CALL dispatch(KilnOwner owner, KilnStr id, const KilnMapActionRequest* request) {
    if (!owner || !id_ok(id) || !request || request->size < sizeof *request || !request->player ||
        !std::isfinite(request->x) || !std::isfinite(request->z)) return KILN_ERR_INVALID_ARGUMENT;
    if (!api()->world(KILN_WORLD_SERVER)) return KILN_ERR_UNAVAILABLE;
    if (!tick::on_tick_thread()) return KILN_ERR_WRONG_THREAD;
    try {
        if (!reg::owner_alive(owner)) return KILN_ERR_REVOKED;
        const auto e = registry.find(owner, id);
        if (!e || !e->live) return KILN_ERR_NOT_FOUND;
        struct Call { const Entry* e; const KilnMapActionRequest* r; } c{e.get(), request};
        unsigned long code = 0;
        if (!guard::task([](void* p) { auto& c = *static_cast<Call*>(p); c.e->fn(c.r, c.e->user); }, &c, &code)) {
            registry.fault(e); return KILN_ERR_INTERNAL;
        }
        return KILN_OK;
    } catch (...) { return KILN_ERR_INTERNAL; }
}
bool init() {
    const auto owner = reg::owner_create("kiln.map.actions");
    return reg::add_owner_retiring(owner, [](KilnOwner retiring, void*) { registry.retire(retiring); }, nullptr, nullptr) == KILN_OK;
}
const KilnMapActionsApi table{{sizeof(KilnMapActionsApi), KILN_MAP_ACTIONS_VERSION}, set, remove, visit, dispatch};
}
}
KILN_SERVICE(map_actions, KILN_MAP_ACTIONS_SERVICE, KILN_MAP_ACTIONS_VERSION, &kiln::map_actions::table, &kiln::map_actions::init);
