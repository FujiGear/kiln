// SPDX-License-Identifier: MIT
// The jump-choice listener loop and copy-on-write registry on the Linux host: no game, Windows or Wine.
#include <array>
#include <cstddef>
#include <cstdio>
#include <thread>

#include "../jump_logic.h"

using namespace kiln::jump;

static_assert(sizeof(KilnJumpChoice) == 12 && alignof(KilnJumpChoice) == 4);
static_assert(offsetof(KilnJumpChoice, entity) == 4 && offsetof(KilnJumpChoice, world) == 8 &&
              offsetof(KilnJumpChoice, original) == 9 && offsetof(KilnJumpChoice, chosen) == 10);
static_assert(sizeof(KilnJumpStatus) == 176 && offsetof(KilnJumpStatus, listeners) == 8 &&
              offsetof(KilnJumpStatus, calls) == 16 && offsetof(KilnJumpStatus, reason) == 48);
static_assert(sizeof(KilnJumpApi) == 32 && offsetof(KilnJumpApi, listen) == 8 &&
              offsetof(KilnJumpApi, unlisten) == 16 && offsetof(KilnJumpApi, status) == 24);

static int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

struct Handler {
    uint8_t target = 1;
    bool fault = false, clobber = false;
    unsigned calls = 0;
    KilnJumpChoice seen{};
};

void KILN_CALL choose(KilnJumpChoice* c, void* user) {
    auto& h = *static_cast<Handler*>(user);
    h.seen = *c;
    ++h.calls;
    c->chosen = h.target;
    if (h.clobber) c->size = 0, c->entity = 999, c->world = 255, c->original = 255, c->reserved = 255;
}

// Simulate a fault after the callback has changed its local record: production's invoker returns false on SEH.
bool invoke(const Listener& listener, KilnJumpChoice& choice) {
    listener.fn(&choice, listener.user);
    return !static_cast<Handler*>(listener.user)->fault;
}

void run(Listeners& listeners, uint8_t& type, Counters& counters, KilnEntity entity = 42,
         uint8_t world = KILN_JUMP_WORLD_SERVER) {
    auto read = listeners.read();
    if (const auto* list = read.get()) apply(type, entity, world, *list, counters, invoke);
}

void basic() {
    Listeners listeners;
    Counters counters;
    std::array<uint8_t, 12> result;
    result.fill(0xa5);
    result[8] = 14;
    run(listeners, result[8], counters);
    CHECK(listeners.empty());
    CHECK(result[8] == 14 && counters.calls == 0 && counters.changed == 0);
    Handler h;
    KilnHandle handle = 99;
    CHECK(listeners.listen(10, nullptr, &h, &handle) == KILN_ERR_INVALID_ARGUMENT && handle == 0);
    CHECK(listeners.listen(10, choose, &h, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(listeners.listen(10, choose, &h, &handle) == KILN_OK && handle != 0);
    CHECK(!listeners.empty() && listeners.count() == 1);
    run(listeners, result[8], counters);
    CHECK(result[8] == 1 && h.calls == 1 && h.seen.original == 14 && h.seen.chosen == 14);
    CHECK(h.seen.size == sizeof(KilnJumpChoice) && h.seen.entity == 42 && h.seen.world == KILN_JUMP_WORLD_SERVER);
    CHECK(h.seen.reserved == 0);
    CHECK(counters.calls == 1 && counters.changed == 1 && counters.refused == 0 && counters.faults == 0);
    bool untouched = true;
    for (size_t i = 0; i < result.size(); ++i) if (i != 8 && result[i] != 0xa5) untouched = false;
    CHECK(untouched);  // especially result+0: the game's success/failure status is never changed
    run(listeners, result[8], counters);
    CHECK(counters.calls == 2 && counters.changed == 1);  // same chosen value: no write/change
    CHECK(listeners.unlisten(handle) == KILN_OK && listeners.count() == 0);
    CHECK(listeners.unlisten(handle) == KILN_ERR_NOT_FOUND);
    run(listeners, result[8], counters);
    CHECK(h.calls == 2 && counters.calls == 2 && result[8] == 1);
}

void refusals_and_faults() {
    Listeners listeners;
    Counters counters;
    Handler h;
    KilnHandle handle = 0;
    CHECK(listeners.listen(10, choose, &h, &handle) == KILN_OK);
    uint8_t type = 14;
    for (uint8_t invalid : {uint8_t{20}, uint8_t{255}}) {
        h.target = invalid;
        run(listeners, type, counters);
        CHECK(type == 14);
    }
    CHECK(counters.refused == 2 && counters.changed == 0 && counters.calls == 2);
    h.target = 1;
    h.fault = true;
    run(listeners, type, counters);
    CHECK(type == 14 && counters.faults == 1 && counters.refused == 2 && counters.changed == 0);
    h.fault = false;
    h.target = 0;
    run(listeners, type, counters);
    CHECK(type == 0 && counters.changed == 1);  // all 20 vanilla values are allowed, including Invalid
    h.target = 19;
    run(listeners, type, counters);
    CHECK(type == 19 && counters.changed == 2);
}

void order_and_worlds() {
    Listeners listeners;
    Counters counters;
    Handler first, second;
    first.target = 5;
    first.clobber = true;
    second.target = 1;
    KilnHandle a = 0, b = 0;
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_OK);
    CHECK(listeners.listen(20, choose, &second, &b) == KILN_OK && b > a);
    uint8_t type = 14;
    run(listeners, type, counters);
    CHECK(type == 1 && first.seen.chosen == 14 && second.seen.chosen == 5);
    CHECK(second.seen.original == 14 && second.seen.entity == 42 && second.seen.world == KILN_JUMP_WORLD_SERVER);
    CHECK(second.seen.size == sizeof(KilnJumpChoice) && second.seen.reserved == 0);
    CHECK(counters.calls == 1 && counters.changed == 1);
    type = 14;
    second.fault = true;
    run(listeners, type, counters, 7, KILN_JUMP_WORLD_PREDICTION);
    CHECK(type == 5 && counters.faults == 1 && counters.changed == 2);
    CHECK(first.seen.entity == 7 && first.seen.world == KILN_JUMP_WORLD_PREDICTION);
    CHECK(second.seen.entity == 7 && second.seen.world == KILN_JUMP_WORLD_PREDICTION && second.seen.chosen == 5);
    type = 14;
    second.fault = false;
    second.target = 255;
    run(listeners, type, counters);
    CHECK(type == 5 && counters.refused == 1 && counters.changed == 3);
    type = 14;
    first.fault = true;
    second.target = 1;
    run(listeners, type, counters);
    CHECK(type == 1 && second.seen.chosen == 14 && counters.faults == 2);
    type = 14;
    first.fault = false;
    second.target = 14;
    run(listeners, type, counters);
    CHECK(type == 14 && counters.calls == 5 && counters.changed == 4);  // last listener restored the original
}

void removal_and_snapshots() {
    Listeners listeners;
    Counters counters;
    Handler first, second;
    first.target = 5;
    KilnHandle a = 0, b = 0;
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_OK);
    auto old = listeners.read();
    CHECK(old.get() && old.get()->size() == 1);
    CHECK(listeners.listen(20, choose, &second, &b) == KILN_OK);
    uint8_t type = 14;
    apply(type, 42, KILN_JUMP_WORLD_SERVER, *old.get(), counters, invoke);
    CHECK(type == 5 && second.calls == 0);  // a reader keeps the immutable registration-order snapshot
    CHECK(listeners.unlisten(a) == KILN_OK);
    type = 14;
    apply(type, 42, KILN_JUMP_WORLD_SERVER, *old.get(), counters, invoke);
    CHECK(type == 14 && first.calls == 1);  // an old snapshot may not start an unlistened callback
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_OK);
    KilnHandle c = 0;
    CHECK(listeners.listen(10, choose, &first, &c) == KILN_OK);
    auto before_retire = listeners.read();
    listeners.remove_owner(10);
    CHECK(listeners.count() == 1);
    type = 14;
    apply(type, 42, KILN_JUMP_WORLD_SERVER, *before_retire.get(), counters, invoke);
    CHECK(type == 1 && first.calls == 1 && second.calls == 1);
    CHECK(listeners.unlisten(a) == KILN_ERR_NOT_FOUND && listeners.unlisten(c) == KILN_ERR_NOT_FOUND);
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_ERR_REVOKED && a == 0);
    listeners.remove_owner(30);  // remember retirement even when the owner has no listener yet
    CHECK(listeners.listen(30, choose, &first, &a) == KILN_ERR_REVOKED);
    CHECK(listeners.listen(40, choose, &first, &a, [](KilnOwner) -> KilnResult { return KILN_ERR_REVOKED; }) == KILN_ERR_REVOKED);
    CHECK(listeners.unlisten(b) == KILN_OK && listeners.empty());
    listeners.remove_owner(0);
    CHECK(listeners.listen(0, choose, &first, &a) == KILN_OK);  // the core's immortal owner follows Kiln's convention
}

struct RemoveNext { Listeners* listeners; KilnHandle handle; };
void KILN_CALL remove_next(KilnJumpChoice*, void* user) {
    auto& r = *static_cast<RemoveNext*>(user);
    r.listeners->unlisten(r.handle);
}

void removal_during_dispatch() {
    Listeners listeners;
    Counters counters;
    Handler second;
    KilnHandle first = 0, last = 0;
    RemoveNext remove{&listeners, 0};
    CHECK(listeners.listen(10, remove_next, &remove, &first) == KILN_OK);
    CHECK(listeners.listen(20, choose, &second, &last) == KILN_OK);
    remove.handle = last;
    auto read = listeners.read();
    uint8_t type = 14;
    apply(type, 42, KILN_JUMP_WORLD_SERVER, *read.get(), counters,
          [](const Listener& l, KilnJumpChoice& c) { l.fn(&c, l.user); return true; });
    CHECK(type == 14 && second.calls == 0 && listeners.count() == 1 && counters.changed == 0);
}

void concurrent_publication() {
    Listeners listeners;
    Counters counters;
    std::atomic<bool> done{false};
    std::atomic<bool> ok{true};
    // No mutable user data: reader and writer exercise actual snapshot publication/removal under ASan/UBSan.
    std::thread writer([&] {
        for (int i = 0; i < 500; ++i) {
            KilnHandle h = 0;
            if (listeners.listen(10, [](KilnJumpChoice* c, void*) { c->chosen = 1; }, nullptr, &h) != KILN_OK ||
                listeners.unlisten(h) != KILN_OK) ok = false;
        }
        done = true;
    });
    do {
        auto read = listeners.read();
        uint8_t type = 14;
        if (const auto* list = read.get())
            apply(type, 42, KILN_JUMP_WORLD_SERVER, *list, counters,
                  [](const Listener& l, KilnJumpChoice& c) { l.fn(&c, l.user); return true; });
        if (type != 14 && type != 1) ok = false;
    } while (!done.load());
    writer.join();
    CHECK(ok && listeners.empty() && listeners.count() == 0);
    CHECK(counters.changed <= counters.calls && counters.refused == 0 && counters.faults == 0);
}

int main() {
    basic();
    refusals_and_faults();
    order_and_worlds();
    removal_and_snapshots();
    removal_during_dispatch();
    concurrent_publication();
    std::printf("jump_test: %d PASS, %d FAIL\n", pass, fail);
    return fail ? 1 : 0;
}
