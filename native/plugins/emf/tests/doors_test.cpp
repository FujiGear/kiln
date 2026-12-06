// SPDX-License-Identifier: MIT
// Production EMF v38 adapter over a native door service; no game access.
#include "emf_internal.h"
#include "services/kiln_queries.h"
#include <cstdio>
static int checks = 0, failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        if (!(x)) {                                                                                                    \
            ++failures;                                                                                                \
            std::printf("FAIL %d: %s\n", __LINE__, #x);                                                                \
        }                                                                                                              \
    } while (0)
namespace kemf {
const KilnApi *g_api = nullptr;
KilnOwner g_owner = 1;
uint32_t g_side = KILN_SIDE_SERVER;
Services S;
thread_local Context t_ctx;
static Mod mod;
Mod *caller_mod(const void *) { return &mod; }
void unsupported(const Mod *, const char *, const char *) {}
void refuse(const Mod *, const char *, const char *, bool) {}
void note_call(const char *) {}
void fill_terrain(EmfApi *) {}
} // namespace kemf
using namespace kemf;
static KilnQueriesApi service{};
static bool thread = true;
static int calls = 0;
static KilnResult result = KILN_OK;
int main() {
    KilnApi api{};
    g_api = &api;
    api.world = [](uint32_t k) { return k == KILN_WORLD_SERVER ? uintptr_t{0x1000} : uintptr_t{0}; };
    api.on_world_thread = [](uint32_t k) { return thread && k == KILN_WORLD_SERVER; };
    api.service = [](KilnStr n, uint32_t) -> const void * {
        return std::string(n.ptr, n.len) == KILN_QUERIES_SERVICE ? &service : nullptr;
    };
    service.header = {sizeof service, 1};
    service.door_state = [](KilnEntity e, KilnQueryDoor *out) -> KilnResult {
        ++calls;
        CHECK(e == 2000);
        out->state = KILN_DOOR_OPEN | KILN_DOOR_LOCKED;
        return result;
    };
    service.door_bind = [](KilnOwner o, KilnStr key) -> KilnResult {
        CHECK(o == g_owner && std::string(key.ptr, key.len) == "emf");
        return KILN_OK;
    };
    service.door_set = [](KilnOwner o, KilnEntity e, uint32_t open, uint32_t side) -> KilnResult {
        ++calls;
        CHECK(o == g_owner && e == 2000 && open == 1 && side == 2);
        return result;
    };
    service.door_lock = [](KilnOwner o, KilnEntity e, uint32_t on) -> KilnResult {
        ++calls;
        CHECK(o == g_owner && e == 2000 && on == 0);
        return result;
    };
    EmfApi t{};
    fill_v40(&t);
    fill_doors(&t);
    auto *w = reinterpret_cast<EmfWorld *>(uintptr_t{0x1000});
    ContextScope scope(&mod, w, true);
    CHECK(t.door_state(w, 2000) == (EMF_DOOR_OPEN | EMF_DOOR_LOCKED));
    CHECK(t.door_set(w, 2000, 1, 2));
    CHECK(t.door_lock(w, 2000, 0));
    result = KILN_ERR_UNAVAILABLE;
    CHECK(t.door_state(w, 2000) == EMF_DOOR_NONE);
    CHECK(!t.door_set(w, 2000, 1, 2));
    result = KILN_OK;
    const auto before = calls;
    CHECK(!t.door_set(w, 2000, 1, 3));
    CHECK(!t.door_set(w, 2000, 2, 0));
    CHECK(!t.door_lock(w, 2000, 2));
    CHECK(!t.door_set(nullptr, 2000, 1, 2));
    thread = false;
    CHECK(!t.door_lock(w, 2000, 0));
    thread = true;
    {
        ContextScope worker(&mod, w, false);
        CHECK(t.door_state(w, 2000) == EMF_DOOR_NONE);
    }
    CHECK(calls == before);
    service.header.size = offsetof(KilnQueriesApi, door_bind);
    CHECK(!t.door_set(w, 2000, 1, 2));
    std::printf("doors_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
