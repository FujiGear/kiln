// SPDX-License-Identifier: MIT
// Production adapter and real native registry model, no game/transport.
#include "emf_internal.h"
#include "map_actions_registry.h"
#include <cstdio>
#include <limits>
namespace kemf {
const KilnApi* g_api = nullptr;
uint32_t g_side = KILN_SIDE_SERVER;
Services S;
thread_local Context t_ctx;
static Mod mod, other;
static Mod* current = &mod;
static bool fault = false, thread = true;
Mod* caller_mod(const void*) { return current; }
void unsupported(const Mod*, const char*, const char*) {}
void refuse(const Mod*, const char*, const char*, bool) {}
void note_call(const char*) {}
void fill_terrain(EmfApi*) {}
EmfWorld* world_of_kind(uint32_t kind) { return kind == KILN_WORLD_SERVER ? reinterpret_cast<EmfWorld*>(0x1000) : nullptr; }
bool on_thread_of(EmfWorld* w) { return thread && w == world_of_kind(KILN_WORLD_SERVER); }
bool guarded(Mod*, const char*, ThunkFn fn, void* user) { if (fault) return false; fn(user); return !fault; }
bool commands_is_admin(uint32_t entity, uint64_t account) { return entity == 42 && account == 9; }
}
using namespace kemf;
using kiln::map_actions::str;
static kiln::map_actions::Registry registry;
static int checks, failures, called;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static KilnResult KILN_CALL set(KilnOwner owner, const KilnMapActionSpec* s, KilnMapActionFn fn, void* u) {
    return registry.set(owner, "emf:" + std::to_string(owner), s, fn, u);
}
static KilnResult KILN_CALL remove_(KilnOwner owner, KilnStr id) { return registry.remove(owner, id); }
static KilnMapActionsApi table{{sizeof table, 1}, set, remove_, nullptr, nullptr};
static bool present = true;
static const void* KILN_CALL service(KilnStr s, uint32_t) { return present && sv(s) == KILN_MAP_ACTIONS_SERVICE ? &table : nullptr; }
static void cb(EmfWorld* world, const EmfMapDone* d, void*) {
    ++called;
    CHECK(world == world_of_kind(KILN_WORLD_SERVER) && t_ctx.world_cb && t_ctx.mod == &mod);
    CHECK(d->size == sizeof *d && d->player == 42 && d->admin == 1 && d->x == 5 && d->z == 8);
    CHECK(std::string(d->action) == "teleport");
}
int main() {
    KilnApi api{}; api.service = service; g_api = &api; mod.owner = 7; other.owner = 8;
    EmfApi t{}; fill_v40(&t); fill_actions(&t);
    CHECK(t.map_action("teleport", "Teleport", 0, cb, nullptr));
    uint64_t revision;
    auto snapshot = registry.snapshot(&revision);
    CHECK(snapshot.size() == 1 && snapshot[0]->hold == 1000 && snapshot[0]->name == "Teleport");
    auto first = snapshot[0];
    CHECK(t.map_action("teleport", nullptr, 50000, cb, nullptr));
    auto action = registry.find(mod.owner, kstr("teleport"));
    CHECK(!first->live && action && action->hold == 10000 && action->name == "teleport");
    current = &other;
    CHECK(!t.map_action("teleport", "Take over", 1000, cb, nullptr));
    CHECK(!t.map_action("teleport", nullptr, 0, nullptr, nullptr));
    current = &mod;
    for (auto id : {"", "bad id", "a/b", "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"}) CHECK(!t.map_action(id, nullptr, 0, cb, nullptr));
    CHECK(!t.map_action(nullptr, nullptr, 0, cb, nullptr));
    KilnMapActionRequest r{sizeof r, 42, 9, 5, 8};
    action->fn(&r, action->user); CHECK(called == 1 && !t_ctx.world_cb);
    thread = false; action->fn(&r, action->user); CHECK(called == 1); thread = true;
    r.x = std::numeric_limits<double>::quiet_NaN(); action->fn(&r, action->user); CHECK(called == 1); r.x = 5;
    r.z = 10241; action->fn(&r, action->user); CHECK(called == 1); r.z = 8;
    CHECK(t.map_action("teleport", nullptr, 0, nullptr, nullptr));
    action->fn(&r, action->user); CHECK(called == 1);
    CHECK(!t.map_action("teleport", nullptr, 0, nullptr, nullptr));
    CHECK(t.map_action("teleport", "Again", 20, cb, nullptr));
    action = registry.find(mod.owner, kstr("teleport"));
    fault = true; action->fn(&r, action->user); fault = false;
    CHECK(!registry.find(mod.owner, kstr("teleport")));
    // A handler can replace itself and then fault; the replacement is a different registration.
    CHECK(t.map_action("teleport", "Original", 1000, [](EmfWorld*, const EmfMapDone*, void* user) {
        auto* t = static_cast<EmfApi*>(user);
        CHECK(t->map_action("teleport", "Replacement", 1000, cb, nullptr));
        fault = true;
    }, &t));
    action = registry.find(mod.owner, kstr("teleport"));
    action->fn(&r, action->user); fault = false;
    CHECK(registry.find(mod.owner, kstr("teleport")) != nullptr);
    CHECK(t.map_action("teleport", nullptr, 0, nullptr, nullptr));
    // No native registration count cap, and removal/retirement do not invalidate a visitor's immutable strings.
    for (int i = 0; i < 1100; ++i) CHECK(t.map_action(("a" + std::to_string(i)).c_str(), "Label", 0, cb, nullptr));
    snapshot = registry.snapshot(&revision); CHECK(snapshot.size() == 1100);
    registry.retire(mod.owner); CHECK(registry.snapshot(&revision).empty() && snapshot[0]->name == "Label" && !snapshot[0]->live);
    present = false; CHECK(!t.map_action("off", "Off", 0, cb, nullptr));
    std::printf("actions_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
