// SPDX-License-Identifier: MIT
// gate: binder hosted (EMF's door contract over native queries; no engine reads or writes)
#include <intrin.h>
#include "emf_internal.h"
#include "services/kiln_queries.h"
namespace kemf {
namespace {
const KilnQueriesApi *service() {
    if (!g_api || !g_api->service)
        return nullptr;
    const auto *s = static_cast<const KilnQueriesApi *>(
        g_api->service(KilnStr{KILN_QUERIES_SERVICE, sizeof(KILN_QUERIES_SERVICE) - 1}, 1));
    return s && s->header.size >= offsetof(KilnQueriesApi, door_release_owner) + sizeof(s->door_release_owner) &&
                   s->door_bind && s->door_state && s->door_set && s->door_lock
               ? s
               : nullptr;
}
bool context(EmfWorld *w) {
    return w && g_api && g_api->world && g_api->on_world_thread &&
           reinterpret_cast<uintptr_t>(w) == g_api->world(KILN_WORLD_SERVER) &&
           g_api->on_world_thread(KILN_WORLD_SERVER) && t_ctx.world_cb && t_ctx.world == w;
}
const KilnQueriesApi *ready(Mod *m, const char *fn) {
    const auto *s = service();
    if (!s || s->door_bind(g_owner, KilnStr{"emf", 3}) != KILN_OK) {
        unsupported(m, fn, "native directional door service is unavailable");
        return nullptr;
    }
    return s;
}
uint32_t state(EmfWorld *w, uint32_t entity) {
    auto *m = caller_mod(_ReturnAddress());
    note_call("door_state");
    if (!context(w) || !entity)
        return EMF_DOOR_NONE;
    const auto *s = ready(m, "door_state");
    if (!s)
        return EMF_DOOR_NONE;
    KilnQueryDoor d{};
    d.size = sizeof d;
    const auto rc = s->door_state(entity, &d);
    if (rc == KILN_ERR_UNAVAILABLE)
        unsupported(m, "door_state", "qualified native door state is unavailable");
    return rc == KILN_OK ? d.state : EMF_DOOR_NONE;
}
bool set(EmfWorld *w, uint32_t entity, uint32_t open, uint32_t side) {
    auto *m = caller_mod(_ReturnAddress());
    note_call("door_set");
    if (!context(w) || !entity || open > 1 || side > 2)
        return false;
    const auto *s = ready(m, "door_set");
    if (!s)
        return false;
    const auto rc = s->door_set(g_owner, entity, open, side);
    if (rc != KILN_OK)
        refuse(m, "door_set", "native door refused (not a door, logic-driven, already so, or unavailable)");
    return rc == KILN_OK;
}
bool lock(EmfWorld *w, uint32_t entity, uint32_t locked) {
    auto *m = caller_mod(_ReturnAddress());
    note_call("door_lock");
    if (!context(w) || !entity || locked > 1)
        return false;
    const auto *s = ready(m, "door_lock");
    if (!s)
        return false;
    const auto rc = s->door_lock(g_owner, entity, locked);
    if (rc != KILN_OK)
        refuse(m, "door_lock", "native door lock refused (logic-driven, no prompt, or persistence unavailable)");
    return rc == KILN_OK;
}
} // namespace
void fill_doors(EmfApi *t) {
    t->door_state = &state;
    t->door_set = &set;
    t->door_lock = &lock;
}
void doors_on_ready() {
    if (const auto *s = service())
        s->door_bind(g_owner, KilnStr{"emf", 3});
}
void doors_shutdown() {
    if (const auto *s = service(); s && s->door_release_owner)
        s->door_release_owner(g_owner);
}
} // namespace kemf
