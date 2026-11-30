// SPDX-License-Identifier: MIT
// The loot listener loop and copy-on-write registry on the Linux host: no game, Windows or Wine.
#include <array>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <thread>

#include "../loot_logic.h"

using namespace kiln::loot;

static_assert(sizeof(KilnLootRoll) == 36 && alignof(KilnLootRoll) == 4);
static_assert(offsetof(KilnLootRoll, source) == 4 && offsetof(KilnLootRoll, opener) == 8 &&
              offsetof(KilnLootRoll, scene_node) == 12 && offsetof(KilnLootRoll, kind) == 16 &&
              offsetof(KilnLootRoll, base_level) == 20 && offsetof(KilnLootRoll, range_max) == 32);
static_assert(sizeof(KilnLootStatus) == 176 && offsetof(KilnLootStatus, listeners) == 8 &&
              offsetof(KilnLootStatus, calls) == 16 && offsetof(KilnLootStatus, reason) == 48);
static_assert(sizeof(KilnLootApi) == 32 && offsetof(KilnLootApi, listen) == 8 &&
              offsetof(KilnLootApi, unlisten) == 16 && offsetof(KilnLootApi, status) == 24);

static int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

struct Handler {
    Levels target{25, 0, 0, 0};
    bool fault = false, clobber = false, floor = false;
    unsigned calls = 0;
    KilnLootRoll seen{};
};

void KILN_CALL choose(KilnLootRoll* roll, void* user) {
    auto& h = *static_cast<Handler*>(user);
    h.seen = *roll;
    ++h.calls;
    if (h.floor) {
        // A pre-item-clamp floor L requires base + offset + min(range) >= L, not just base >= L.
        const float minimum = roll->level_offset + std::min(roll->range_min, roll->range_max);
        roll->base_level = std::max(roll->base_level, h.target.base_level - minimum);
    } else {
        roll->base_level = h.target.base_level;
        roll->level_offset = h.target.level_offset;
        roll->range_min = h.target.range_min;
        roll->range_max = h.target.range_max;
    }
    if (h.clobber) roll->size = 0, roll->source = 999, roll->opener = 999, roll->scene_node = 999, roll->kind = 999;
}

// Simulate a fault after changes to the local callback record; production returns false on SEH.
bool invoke(const Listener& listener, KilnLootRoll& roll) {
    listener.fn(&roll, listener.user);
    return !static_cast<Handler*>(listener.user)->fault;
}

void run(Listeners& listeners, Levels& levels, Counters& counters, KilnEntity source = 42,
         KilnEntity opener = 7, uint32_t scene_node = 123) {
    if (listeners.empty()) return;
    auto read = listeners.read();
    if (const auto* list = read.get()) apply(levels, source, opener, scene_node, *list, counters, invoke);
}

void basic() {
    Listeners listeners;
    Counters counters;
    struct Context { uint32_t before; Levels levels; uint32_t after; } context{0xABCD, {12, -3, -2, 4}, 0xDCBA};
    const Levels original = context.levels;
    run(listeners, context.levels, counters);
    CHECK(listeners.empty() && same(context.levels, original));
    CHECK(counters.calls == 0 && counters.changed == 0 && counters.refused == 0 && counters.faults == 0);
    Handler h;
    KilnHandle handle = 99;
    CHECK(listeners.listen(10, nullptr, &h, &handle) == KILN_ERR_INVALID_ARGUMENT && handle == 0);
    CHECK(listeners.listen(10, choose, &h, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(listeners.listen(10, choose, &h, &handle) == KILN_OK && handle != 0);
    CHECK(!listeners.empty() && listeners.count() == 1);
    run(listeners, context.levels, counters);
    CHECK(same(context.levels, h.target) && h.calls == 1);
    CHECK(h.seen.size == sizeof(KilnLootRoll) && h.seen.source == 42 && h.seen.opener == 7);
    CHECK(h.seen.scene_node == 123 && h.seen.kind == KILN_LOOT_CONTAINER);
    CHECK(h.seen.base_level == 12 && h.seen.level_offset == -3 && h.seen.range_min == -2 && h.seen.range_max == 4);
    CHECK(context.before == 0xABCD && context.after == 0xDCBA);
    CHECK(counters.calls == 1 && counters.changed == 1 && counters.refused == 0 && counters.faults == 0);
    run(listeners, context.levels, counters);
    CHECK(counters.calls == 2 && counters.changed == 1);  // unchanged answer is not written again
    CHECK(listeners.unlisten(handle) == KILN_OK && listeners.count() == 0);
    CHECK(listeners.unlisten(handle) == KILN_ERR_NOT_FOUND);
    run(listeners, context.levels, counters);
    CHECK(h.calls == 2 && counters.calls == 2 && same(context.levels, h.target));
    CHECK(server_world(KILN_WORLD_SERVER));
    CHECK(!server_world(KILN_WORLD_PREDICTION) && !server_world(KILN_WORLD_CLIENT) && !server_world(255));
}

void floor_and_finite_values() {
    Listeners listeners;
    Counters counters;
    Handler h;
    h.floor = true;
    KilnHandle handle = 0;
    CHECK(listeners.listen(10, choose, &h, &handle) == KILN_OK);
    Levels levels{12, -3, -2, 4};
    run(listeners, levels, counters);
    CHECK(levels.base_level == 30 && levels.level_offset == -3 && levels.range_min == -2 && levels.range_max == 4);
    CHECK(levels.base_level + levels.level_offset + std::min(levels.range_min, levels.range_max) == 25);
    h.floor = false;
    const Levels previous = levels;
    for (float invalid : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity()}) {
        for (int field = 0; field < 4; ++field) {
            h.target = {10, 1, 2, 3};
            switch (field) {
                case 0: h.target.base_level = invalid; break;
                case 1: h.target.level_offset = invalid; break;
                case 2: h.target.range_min = invalid; break;
                case 3: h.target.range_max = invalid; break;
            }
            run(listeners, levels, counters);
            CHECK(same(levels, previous));
        }
    }
    CHECK(counters.refused == 12 && counters.changed == 1 && counters.calls == 13 && counters.faults == 0);
    h.target = {-50, 100, 7, -4};
    run(listeners, levels, counters);
    CHECK(same(levels, h.target) && counters.changed == 2);  // no arbitrary range/order/nonnegative policy
    h.target = {std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), 0, 0};
    run(listeners, levels, counters);
    CHECK(same(levels, h.target) && counters.changed == 3);
}

void order_faults_and_readonly_fields() {
    Listeners listeners;
    Counters counters;
    Handler first, second;
    first.target = {10, 2, -1, 3};
    first.clobber = true;
    second.target = {25, 0, 0, 0};
    KilnHandle a = 0, b = 0;
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_OK);
    CHECK(listeners.listen(20, choose, &second, &b) == KILN_OK && b > a);
    const Levels original{12, -3, -2, 4};
    Levels levels = original;
    run(listeners, levels, counters);
    CHECK(same(levels, second.target) && second.seen.base_level == 10 && second.seen.level_offset == 2);
    CHECK(second.seen.range_min == -1 && second.seen.range_max == 3);
    CHECK(second.seen.size == sizeof(KilnLootRoll) && second.seen.source == 42 && second.seen.opener == 7);
    CHECK(second.seen.scene_node == 123 && second.seen.kind == KILN_LOOT_CONTAINER);
    CHECK(counters.calls == 1 && counters.changed == 1);
    levels = original;
    second.fault = true;
    run(listeners, levels, counters, 8, 0, 456);
    CHECK(same(levels, first.target) && counters.faults == 1 && counters.changed == 2);
    CHECK(second.seen.source == 8 && second.seen.opener == 0 && second.seen.scene_node == 456);
    levels = original;
    first.fault = true;
    second.fault = false;
    run(listeners, levels, counters);
    CHECK(same(levels, second.target) && second.seen.base_level == original.base_level && counters.faults == 2);
    levels = original;
    first.fault = false;
    second.target.range_max = std::numeric_limits<float>::infinity();
    run(listeners, levels, counters);
    CHECK(same(levels, first.target) && counters.refused == 1 && counters.changed == 4);
    levels = original;
    second.target = original;
    run(listeners, levels, counters);
    CHECK(same(levels, original) && counters.calls == 5 && counters.changed == 4);  // last listener restores the game values
    CHECK(listeners.unlisten(b) == KILN_OK);
    first.fault = true;
    levels = original;
    run(listeners, levels, counters);
    CHECK(same(levels, original) && counters.faults == 3 && counters.changed == 4);
    levels.base_level = std::numeric_limits<float>::quiet_NaN();
    const Levels nonfinite = levels;
    run(listeners, levels, counters);
    CHECK(same(levels, nonfinite) && counters.changed == 4);  // fault-only snapshot never rewrites a preexisting NaN
}

void removal_and_snapshots() {
    Listeners listeners;
    Counters counters;
    Handler first, second;
    first.target = {10, 0, 0, 0};
    KilnHandle a = 0, b = 0;
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_OK);
    auto old = listeners.read();
    CHECK(old.get() && old.get()->size() == 1);
    CHECK(listeners.listen(20, choose, &second, &b) == KILN_OK);
    Levels levels{12, 0, 0, 0};
    apply(levels, 42, 7, 123, *old.get(), counters, invoke);
    CHECK(same(levels, first.target) && second.calls == 0);
    CHECK(listeners.unlisten(a) == KILN_OK);
    levels = {12, 0, 0, 0};
    apply(levels, 42, 7, 123, *old.get(), counters, invoke);
    CHECK(levels.base_level == 12 && first.calls == 1);  // old snapshots cannot admit a removed listener
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_OK);
    KilnHandle c = 0;
    CHECK(listeners.listen(10, choose, &first, &c) == KILN_OK);
    auto before_retire = listeners.read();
    listeners.remove_owner(10);
    CHECK(listeners.count() == 1);
    apply(levels, 42, 7, 123, *before_retire.get(), counters, invoke);
    CHECK(same(levels, second.target) && first.calls == 1 && second.calls == 1);
    CHECK(listeners.unlisten(a) == KILN_ERR_NOT_FOUND && listeners.unlisten(c) == KILN_ERR_NOT_FOUND);
    CHECK(listeners.listen(10, choose, &first, &a) == KILN_ERR_REVOKED && a == 0);
    listeners.remove_owner(30);
    CHECK(listeners.listen(30, choose, &first, &a) == KILN_ERR_REVOKED);
    CHECK(listeners.listen(40, choose, &first, &a, [](KilnOwner) -> KilnResult { return KILN_ERR_REVOKED; }) == KILN_ERR_REVOKED);
    CHECK(listeners.unlisten(b) == KILN_OK && listeners.empty());
    listeners.remove_owner(0);
    CHECK(listeners.listen(0, choose, &first, &a) == KILN_OK);
}

struct RemoveNext { Listeners* listeners; KilnHandle handle; };
void KILN_CALL remove_next(KilnLootRoll*, void* user) {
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
    Levels levels{12, 0, 0, 0};
    apply(levels, 42, 7, 123, *read.get(), counters,
          [](const Listener& l, KilnLootRoll& roll) { l.fn(&roll, l.user); return true; });
    CHECK(levels.base_level == 12 && second.calls == 0 && listeners.count() == 1 && counters.changed == 0);
}

void concurrent_publication() {
    Listeners listeners;
    Counters counters;
    std::atomic<bool> done{false}, ok{true};
    std::thread writer([&] {
        for (int i = 0; i < 500; ++i) {
            KilnHandle h = 0;
            if (listeners.listen(10, [](KilnLootRoll* roll, void*) { roll->base_level = 25; }, nullptr, &h) != KILN_OK ||
                listeners.unlisten(h) != KILN_OK) ok = false;
        }
        done = true;
    });
    do {
        auto read = listeners.read();
        Levels levels{12, 0, 0, 0};
        if (const auto* list = read.get())
            apply(levels, 42, 7, 123, *list, counters,
                  [](const Listener& l, KilnLootRoll& roll) { l.fn(&roll, l.user); return true; });
        if (levels.base_level != 12 && levels.base_level != 25) ok = false;
    } while (!done.load());
    writer.join();
    CHECK(ok && listeners.empty() && listeners.count() == 0);
    CHECK(counters.changed <= counters.calls && counters.refused == 0 && counters.faults == 0);
}

int main() {
    basic();
    floor_and_finite_values();
    order_faults_and_readonly_fields();
    removal_and_snapshots();
    removal_during_dispatch();
    concurrent_publication();
    std::printf("loot_test: %d PASS, %d FAIL\n", pass, fail);
    return fail ? 1 : 0;
}
