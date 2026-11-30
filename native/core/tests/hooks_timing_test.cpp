// SPDX-License-Identifier: MIT
// Host tests of handler-exclusive accounting and the additive slowHooks field. No Windows code executes here.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <new>
#include <sstream>
#include <thread>

#include "services/kiln_hooks.h"
#include "../src/services/hooks_timing.h"
#include "../src/tick_stats.h"

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char* what) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}
struct Clock {
    static inline thread_local uint64_t ticks = 0;
    static uint64_t now() { return ticks; }
};
using namespace kiln::hooks::timing;
using Handler = Scope<Clock>;
using Original = Pause<Clock>;
using HandlerPause = Original;
// Only preparation failure and the Windows call adapter are faked. The try/catch is extracted from typed dispatch.
struct Preparation {
    void prepare(void*, uint32_t) { throw std::bad_alloc(); }
};
struct PreparationLink {
    uint32_t sret_size = 128, arg_count = 0;
    void* cont = nullptr;
};
unsigned forwarded = 0;
void kiln_hk_call_frame(void*, KilnCallFrame* frame, uint32_t) {
    ++forwarded;
    Clock::ticks += 1000;  // the original must not be charged to an enclosing handler
    frame->rax = 42;
}
void failed_preparation(KilnCallFrame* frame, PreparationLink* link) {
    Preparation st;
#include "hooks_timing_prepare.g.h"
}
void dispatch(Counter& counter, uint64_t ticks) {
    Handler handler(counter);
    Clock::ticks += ticks;
}
std::string read(const char* path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
std::string body(const std::string& src, const char* name) {
    const auto a = src.find(name), b = a == std::string::npos ? a : src.find("\n}\n", a);
    return a == std::string::npos || b == std::string::npos ? "" : src.substr(a, b - a);
}
}

int main(int argc, char** argv) {
    Counter a, b;
    {
        Handler handler(a);
        Clock::ticks += 10;
        {
            Original continuation;
            Clock::ticks += 1000; // the game's code is not handler time
            dispatch(b, 20);     // another link in the continuation still counts its own handler
            Clock::ticks += 1000;
        }
        Clock::ticks += 30;
        dispatch(b, 40); // a nested hook called directly by a handler is also exclusive
        Clock::ticks += 50;
    }
    check(a.read().ticks == 90 && a.read().calls == 1, "handler excludes original, continuation and nested handlers");
    check(b.read().ticks == 60 && b.read().calls == 2, "nested handlers count once, independently of their caller");
    {
        Handler handler(a);
        Clock::ticks += 5;
        try {
            Original continuation;
            Clock::ticks += 500;
            throw 1;
        } catch (int) {}
        Clock::ticks += 5;
    }
    check(a.read().ticks == 100 && a.read().calls == 2, "continuation unwind resumes handler accounting");
    dispatch(b, 7);
    check(b.read().ticks == 67 && b.read().calls == 3, "handler exit restores the thread-local accounting stack");
    {
        Original outside; // automatic typed forwarding happens after its handler scope has ended
        Clock::ticks += 100;
        dispatch(b, 0);
    }
    check(b.read().ticks == 67 && b.read().calls == 4, "forwarding outside a handler is harmless, zero-time calls still count");
    {
        Handler handler(a);
        Clock::ticks += 3;
        { Original first; Original nested; Clock::ticks += 1000; }
        Clock::ticks += 4;
        { Original second; Clock::ticks += 1000; }
        Clock::ticks += 5;
    }
    check(a.read().ticks == 112 && a.read().calls == 3, "nested and repeated continuations resume only the paused handler");
    try {
        Handler fault(a);
        Clock::ticks += 8;
        throw 1;
    } catch (int) {}
    dispatch(a, 10);
    check(a.read().ticks == 130 && a.read().calls == 5, "a handler unwind accounts its work and restores TLS for the next dispatch");

    Counter enclosing;
    KilnCallFrame failed_frame{};
    PreparationLink failed_link;
    {
        Handler handler(enclosing);
        Clock::ticks += 4;
        failed_preparation(&failed_frame, &failed_link);
        Clock::ticks += 6;
    }
    check(forwarded == 1 && failed_frame.rax == 42, "typed preparation failure still forwards once and preserves the original result");
    check(enclosing.read().ticks == 10 && enclosing.read().calls == 1,
          "typed preparation failure excludes fallback original time from an enclosing handler");
    const Counts before_fallback = enclosing.read();
    failed_preparation(&failed_frame, &failed_link);  // also safe without an enclosing handler
    dispatch(enclosing, 7);
    check(forwarded == 2 && enclosing.read().ticks == before_fallback.ticks + 7 &&
          enclosing.read().calls == before_fallback.calls + 1,
          "typed preparation fallback restores TLS for subsequent calls");

    Counter concurrent;
    auto work = [&] { for (int i = 0; i < 10000; ++i) dispatch(concurrent, 3); };
    std::thread t1(work), t2(work);
    t1.join(); t2.join();
    check(concurrent.read().ticks == 60000 && concurrent.read().calls == 20000, "relaxed counters retain concurrent handler totals");

    Counter counters[9];
    auto load = [&](size_t i) { return counters[i].read(); };
    Snapshot start, client;
    snapshot(start, 8, load);
    const auto* storage = start.data();
    snapshot(start, 8, load);
    check(start.data() == storage, "an unchanged counter list reuses the snapshot storage");
    dispatch(counters[0], 100); // outside the client step, inside the server step
    snapshot(client, 8, load);
    // Two links on target 0 share mod a; a third link belongs to mod b. Other targets rank individually.
    dispatch(counters[0], 100);
    dispatch(counters[0], 200);
    dispatch(counters[1], 300);
    dispatch(counters[2], 400);
    dispatch(counters[3], 900);
    dispatch(counters[4], 800);
    dispatch(counters[5], 700);
    dispatch(counters[6], 600);
    dispatch(counters[7], 500);
    dispatch(counters[8], 10); // a link installed after the step began
    unsigned descriptions = 0;
    auto describe = [&](size_t i) {
        ++descriptions;
        return Identity{static_cast<uint32_t>(i < 3 ? 0 : i - 2), i < 3 ? "hook\"zero" : "hook" + std::to_string(i - 2),
                        i < 2 ? "mod-a" : "mod\\b"};
    };
    check(slow_hooks(49, start, 9, load, describe, 0.01).empty(), "49 ms step has no slowHooks");
    check(slow_hooks(50, start, 9, load, describe, 0.01).empty(), "exactly 50 ms step has no slowHooks");
    check(descriptions == 0, "fast steps do not look up names or sort hooks");
    auto hooks = slow_hooks(51, start, 9, load, describe, 0.01);
    check(hooks.size() == 5, "slow step retains only five targets");
    check(hooks[0].hook == "hook\"zero" && hooks[1].hook == "hook1" && hooks[4].hook == "hook4",
          "targets ranked by total exclusive handler time, not per-link rank");
    check(hooks[0].handler_ms == 11 && hooks[0].calls == 5, "target milliseconds and calls sum across links");
    check(hooks[0].mods.size() == 2 && hooks[0].mods[0].id == "mod-a" && hooks[0].mods[0].ms == 7 &&
          hooks[0].mods[1].id == "mod\\b" && hooks[0].mods[1].ms == 4, "mod split merges links with the same mod id");
    auto client_hooks = slow_hooks(51, client, 9, load, describe, 0.01);
    check(client_hooks[0].handler_ms == 10 && client_hooks[0].calls == 4, "world snapshots have independent step baselines");
    dispatch(counters[8], 2000);
    auto added = slow_hooks(50.01f, start, 9, load, describe, 0.01);
    check(added[0].hook == "hook6" && std::fabs(added[0].handler_ms - 20.1) < 1e-9 && added[0].calls == 2,
          "new links start at zero, including calls made in their install step");
    snapshot(start, 9, load);
    check(slow_hooks(51, start, 9, load, describe, 0.01).empty(), "no traffic since step start does not repeat old totals");
    auto unavailable = slow_hooks(51, client, 9, load, describe, 0);
    check(unavailable.empty(), "unavailable clock calibration never reports bogus milliseconds");
    const auto tied = slow_hooks(51, Snapshot{}, 2, [](size_t) { return Counts{10, 1}; },
        [](size_t i) { return Identity{static_cast<uint32_t>(i), "same-symbol", "kiln"}; }, 1);
    check(tied.size() == 2 && tied[0].calls == 1 && tied[1].calls == 1,
          "two distinct sites sharing a symbol remain separate targets");

    using namespace kiln::tick::stats;
    Line l;
    l.has_worst = true;
    l.worst_step = 51;
    l.has_total = true;
    l.total = {1, 2, 51};
    const auto old = format(l);
    l.slow_hooks = hooks;
    const auto json = format(l);
    const std::string first = "\"slowHooks\":[{\"hook\":\"hook\\\"zero\",\"handlerMs\":11.000,\"calls\":5,"
                              "\"mods\":[{\"id\":\"mod-a\",\"ms\":7.000},{\"id\":\"mod\\\\b\",\"ms\":4.000}]}";
    check(json.find(first) != std::string::npos, "additive JSON contains escaped target, handlerMs, calls and per-mod ms");
    auto stripped = json;
    const auto key = stripped.find(",\"slowHooks\"");
    // Find the end of the array structurally (nested mods arrays and escaped JSON strings included).
    bool quoted = false, escaped = false;
    int depth = 0;
    size_t close = key;
    for (size_t i = key + 1; i < stripped.size(); ++i) {
        const char c = stripped[i];
        if (quoted) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == '[') ++depth;
        else if (c == ']' && --depth == 0) { close = i + 1; break; }
    }
    check(close > key && stripped[close] == '}', "slowHooks is nested in the worst-step object");
    if (close > key) stripped.erase(key, close - key);
    check(stripped == old, "removing the new key leaves every old JSON field byte-identical");
    l.slow_hooks = slow_hooks(49, start, 9, load, describe, 0.01);
    check(format(l) == old, "fast-step JSON is byte-identical with the optional key absent");
    Worst worst;
    worst.slow_hooks = hooks;
    reset(worst);
    check(worst.slow_hooks.empty(), "new window clears the previous worst step's hooks");
    worst.slow_hooks = hooks;
    Subs subs;
    beat(worst, 1, 2, 3, 0, 0, subs, false);
    check(worst.slow_hooks.empty(), "replacing the worst step clears its previous hooks");

    if (argc != 3) return 2;
    const auto chain = read(argv[1]), tick = read(argv[2]);
    for (const char* fn : {"extern \"C\" uintptr_t kiln_hk_structured_dispatch(",
                          "extern \"C\" void kiln_hk_typed_dispatch(", "extern \"C\" void kiln_hk_mid_dispatch("}) {
        const auto f = body(chain, fn);
        check(f.find("HandlerTimer timer(*link->handler_time)") != std::string::npos, "each dispatcher times its handler");
    }
    check(body(chain, "uintptr_t run_rest(").find("HandlerPause") != std::string::npos &&
          body(chain, "void typed_rest(").find("HandlerPause") != std::string::npos, "both continuation paths pause handler time");
    for (const char* fn : {"uintptr_t server_step(", "uintptr_t other_step("}) {
        const auto f = body(tick, fn);
        check(f.find("chain::timing_snapshot(") != std::string::npos, "each world snapshots counters at step start");
    }
    const auto collector = body(chain, "std::vector<timing::SlowHook> slow_handlers(");
    check(collector.find("timing_snapshot(end)") < collector.find("std::lock_guard lock"),
          "counter deltas close before registry lock waits and string lookups");
    check(collector.find("symbol.empty() ? a.hook : symbol, a.mod") != std::string::npos &&
          chain.find("t->handler_accounts[owner]") != std::string::npos,
          "target/owner accounts share link time and retain installed names after revocation");
    check(body(tick, "void account_worst(").find("chain::slow_handlers(") != std::string::npos,
          "step completion attaches handler deltas to the worst record");
    check(body(tick, "void write_line(").find("l.slow_hooks = w.worst.slow_hooks") != std::string::npos,
          "the minute line carries the worst step's hooks");
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
