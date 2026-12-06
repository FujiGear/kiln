// SPDX-License-Identifier: MIT
// Production service entry points, registry and fault boundary over fake core facilities.
#include "../src/services/map_actions.cpp"
#include "services/kiln_ui.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <stdexcept>
static bool live = true, thread_ok = true, has_world = true;
static kiln::reg::OwnerRetiringFn retire_fn;
namespace kiln {
static KilnApi fake_api{};
const KilnApi* api() { return &fake_api; }
namespace svc { Registrar::Registrar(Service*) {} }
namespace reg {
KilnOwner owner_create(std::string_view) { return 999; }
bool owner_alive(KilnOwner) { return live; }
std::string owner_name(KilnOwner o) { return "native:" + std::to_string(o); }
KilnResult add_owner_retiring(KilnOwner, OwnerRetiringFn fn, void*, KilnHandle*) { retire_fn = fn; return KILN_OK; }
}
namespace tick { bool on_tick_thread() { return thread_ok; } }
namespace guard {
bool task(KilnTaskFn fn, void* user, unsigned long*) { try { fn(user); return true; } catch (...) { return false; } }
}
}
static int checks, calls;
#define CHECK(x) do { ++checks; assert(x); } while (0)
static void KILN_CALL cb(const KilnMapActionRequest*, void*) { ++calls; }
int main() {
    using namespace kiln::map_actions;
    kiln::fake_api.world = [](uint32_t kind) -> uintptr_t { return has_world && kind == KILN_WORLD_SERVER ? 0x1000 : 0; };
    CHECK(sizeof(KilnUiStatus) == 200 && offsetof(KilnUiStatus, capturing) == 9);
    CHECK(init() && retire_fn);
    KilnMapActionSpec spec{sizeof spec, 1000, {"one", 3}, {nullptr, 0}};
    CHECK(table.set(7, &spec, cb, nullptr) == KILN_OK);
    CHECK(table.set(8, &spec, cb, nullptr) == KILN_OK);
    KilnMapActionRequest req{sizeof req, 42, 9, 5, 8};
    CHECK(table.dispatch(7, spec.id, &req) == KILN_OK && calls == 1);
    thread_ok = false; CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_WRONG_THREAD); thread_ok = true;
    has_world = false; CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_UNAVAILABLE); has_world = true;
    req.x = std::numeric_limits<double>::infinity(); CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_INVALID_ARGUMENT); req.x = 5;
    req.player = 0; CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_INVALID_ARGUMENT); req.player = 42;
    CHECK(table.dispatch(9, spec.id, &req) == KILN_ERR_NOT_FOUND);
    uint64_t rev = 0;
    CHECK(table.visit(nullptr, nullptr, &rev) == KILN_OK && rev > 0);
    CHECK(table.visit([](const KilnMapActionDeclaration* d, void*) {
        CHECK(d->size == sizeof *d && std::string_view(d->display_name.ptr, d->display_name.len) == "one");
        CHECK(table.remove(d->owner, d->id) == KILN_OK); // callback is outside lock, snapshot strings remain valid
        CHECK(std::string_view(d->id.ptr, d->id.len) == "one");
    }, nullptr, &rev) == KILN_OK);
    CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_NOT_FOUND);
    CHECK(table.set(7, &spec, [](const KilnMapActionRequest*, void*) { throw std::runtime_error("fault"); }, nullptr) == KILN_OK);
    CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_INTERNAL);
    CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_NOT_FOUND);
    CHECK(table.set(8, &spec, cb, nullptr) == KILN_OK);
    retire_fn(8, nullptr); CHECK(table.dispatch(8, spec.id, &req) == KILN_ERR_NOT_FOUND);
    live = false;
    CHECK(table.set(7, &spec, cb, nullptr) == KILN_ERR_REVOKED);
    CHECK(table.remove(7, spec.id) == KILN_ERR_REVOKED);
    CHECK(table.dispatch(7, spec.id, &req) == KILN_ERR_REVOKED);
    std::printf("map_actions_test: %d checks, 0 failures\n", checks);
}
