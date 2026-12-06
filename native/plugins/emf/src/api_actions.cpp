// SPDX-License-Identifier: MIT
// EMF owns its validation, hold policy, callback context and admin rules; Kiln owns registration and transport.
#include <intrin.h>
#include "emf_internal.h"
#include "services/kiln_map_actions.h"
#include <algorithm>
#include <cmath>
#include <memory>
namespace kemf {
namespace {
struct Action {
    Mod* mod;
    std::string id;
    EmfMapActionCallback cb;
    void* user;
    bool live = true;
};
std::mutex actions_mu;
// Callback storage stays alive until plugin/process teardown, including registrations replaced in flight.
std::vector<std::unique_ptr<Action>> actions;
const KilnMapActionsApi* service() {
    if (!g_api || !g_api->service) return nullptr;
    auto* s = static_cast<const KilnMapActionsApi*>(g_api->service(kstr(KILN_MAP_ACTIONS_SERVICE), 1));
    return s && s->header.size >= sizeof *s && s->set && s->remove ? s : nullptr;
}
bool valid_id(const char* id) {
    if (!id) return false;
    size_t n = 0;
    for (; id[n] && n <= 48; ++n) {
        char c = id[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '.' || c == '-' || c == ':')) return false;
    }
    return n && n <= 48;
}
void KILN_CALL done(const KilnMapActionRequest* r, void* user) {
    if (!r || r->size < sizeof *r || !r->player || !std::isfinite(r->x) || !std::isfinite(r->z) ||
        r->x < 0 || r->z < 0 || r->x > 10240 || r->z > 10240) return;
    auto* a = static_cast<Action*>(user);
    { std::lock_guard lock(actions_mu); if (!a->live) return; }
    auto* world = world_of_kind(KILN_WORLD_SERVER);
    if (!world || !on_thread_of(world)) return;
    EmfMapDone d{};
    d.size = sizeof d; d.player = r->player; d.admin = commands_is_admin(r->player, r->account) ? 1 : 0;
    if (S.client && S.client->state) {
        KilnClientState st{}; st.size = sizeof st;
        if (S.client->state(&st) == KILN_OK && st.session == KILN_SESSION_HOST && st.local_player == r->player) d.admin = 1;
    }
    d.x = r->x; d.z = r->z; d.action = a->id.c_str();
    ContextScope scope(a->mod, world, true);
    struct Call { Action* a; EmfWorld* world; const EmfMapDone* d; } c{a, world, &d};
    if (!guarded(a->mod, "a map action callback", [](void* p) {
        auto& c = *static_cast<Call*>(p); c.a->cb(c.world, c.d, c.a->user);
    }, &c)) {
        { std::lock_guard lock(actions_mu); a->live = false; }
        if (auto* s = service()) s->remove(a->mod->owner, kstr(a->id));
    }
}
bool map_action(const char* id, const char* label, uint32_t hold_ms, EmfMapActionCallback cb, void* user) {
    note_call("map_action");
    Mod* m = caller_mod(_ReturnAddress());
    if (!m || !valid_id(id)) return false;
    const auto* s = service();
    if (!s) { unsupported(m, "map_action", "kiln.map.actions is not available"); return false; }
    std::lock_guard lock(actions_mu);
    Action* old = nullptr;
    for (auto& a : actions) if (a->live && a->id == id) {
        if (a->mod != m) return false; // EMF's ids are global, unlike Kiln's owner-scoped ids
        old = a.get();
    }
    if (!cb) {
        if (!old || s->remove(m->owner, kstr(id)) != KILN_OK) return false;
        old->live = false; return true;
    }
    auto a = std::make_unique<Action>(Action{m, id, cb, user});
    // Upstream announcements ignore durations below 100 ms and use the 1000 ms default.
    KilnMapActionSpec spec{sizeof spec, hold_ms >= 100 ? std::min(hold_ms, 10000u) : 1000u, kstr(id), kstr(label ? label : id)};
    Action* record = a.get();
    actions.push_back(std::move(a)); // allocate before publishing user to another thread
    if (s->set(m->owner, &spec, &done, record) != KILN_OK) { record->live = false; return false; }
    if (old) old->live = false;
    return true;
}
}
void fill_actions(EmfApi* t) { t->map_action = &map_action; }
}
