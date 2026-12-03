// SPDX-License-Identifier: MIT
// Host test of kiln.net's create guard bookkeeping (create_guard.cpp; sigdb net.client_guard, docs/re/network.md "The
// guard on a Kiln client"). Both reader shapes: client 26430625's falls into the template call on a miss (Kiln drops it
// there), clients since 27054636 drop a miss on the game's own branch (Kiln learns of it there). Either way a child of a
// dropped create is dropped at the call, grandchildren too, and each missing template is told once per connection.
#include "../create_guard.h"

#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

int g_failed = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failed;
}

knet::TemplateGuid guid(uint8_t b) {
    knet::TemplateGuid g{};
    g.fill(b);
    return g;
}

void older_reader_drops_at_the_call() {
    knet::CreateGuard g;
    const knet::TemplateGuid lacking = guid(0xA1);
    bool first = false;
    check(g.quiet(), "older: nothing dropped yet: the found path takes no lock");
    check(!g.at_call(true, 10, 0, nullptr, &first) && !first, "older: a found template without a parent goes on");
    check(g.at_call(false, 11, 0, &lacking, &first) && first, "older: a missing template is dropped at the call, told once");
    check(!g.quiet(), "older: something was dropped: the found path checks parents now");
    check(g.at_call(false, 12, 0, &lacking, &first) && !first, "older: the same template again: dropped, not told again");
    check(g.at_call(true, 13, 11, nullptr, &first) && !first, "older: a child of a dropped create is dropped");
    check(g.at_call(true, 14, 13, nullptr, &first), "older: a grandchild too");
    check(!g.at_call(true, 15, 10, nullptr, &first), "older: a child of a create that was not dropped goes on");
    check(!g.at_call(true, 16, 0, nullptr, &first), "older: a found template without a parent goes on after drops too");
    check(g.missing_templates() == 1 && g.dropped_total() == 4, "older: one missing template, four creates dropped");
}

void newer_reader_drops_on_its_own_branch() {
    knet::CreateGuard g;
    const knet::TemplateGuid lacking = guid(0xB2), other = guid(0xC3);
    bool first = false;
    g.game_dropped(20, &lacking, &first);
    check(first, "newer: the game's own drop of a missing template is told once");
    check(!g.quiet(), "newer: the game's drop counts for the parents' check");
    g.game_dropped(21, &lacking, &first);
    check(!first, "newer: the same template again is not told again");
    check(g.at_call(true, 22, 20, nullptr, &first) && !first, "newer: a child of a create the game dropped is dropped at the call");
    check(g.at_call(true, 23, 22, nullptr, &first), "newer: its child too");
    check(!g.at_call(true, 24, 0, nullptr, &first), "newer: a create without a parent goes on");
    g.game_dropped(25, &other, &first);
    check(first, "newer: another missing template is told");
    check(g.missing_templates() == 2 && g.dropped_total() == 5, "newer: two missing templates, five creates dropped (the game's and Kiln's)");
}

void unknown_guid_and_reset() {
    knet::CreateGuard g;
    bool first = false;
    g.game_dropped(30, nullptr, &first);
    check(first, "a drop whose template this build cannot name is told once");
    g.game_dropped(31, nullptr, &first);
    check(!first && g.missing_templates() == 1, "and counted as one template");
    check(g.at_call(true, 32, 31, nullptr, &first), "its children are dropped all the same");
    const uint64_t total = g.dropped_total();
    g.reset();
    check(g.quiet() && g.missing_templates() == 0, "a new connection starts with nothing dropped");
    check(!g.at_call(true, 33, 31, nullptr, &first), "a parent dropped on the last connection does not drop a child now");
    check(g.dropped_total() == total, "the process' total of dropped creates stays");
    const knet::TemplateGuid lacking = guid(0xD4);
    g.game_dropped(34, &lacking, &first);
    check(first, "after a new connection a missing template is told again");
}

void a_dropped_id_the_server_gives_again() {
    // The server may give a dropped entity's id to a new entity after it destroyed the old one. A create of it that goes
    // on means this game has that entity now: its children are created, not dropped as a dropped parent's.
    knet::CreateGuard g;
    const knet::TemplateGuid lacking = guid(0xF6);
    bool first = false;
    g.game_dropped(40, &lacking, &first);
    check(g.at_call(true, 41, 40, nullptr, &first), "reuse: a child of the game's dropped 40 is dropped");
    check(!g.at_call(true, 40, 0, nullptr, &first), "reuse: 40 again, for a template this game has: created");
    check(!g.at_call(true, 42, 40, nullptr, &first), "reuse: a child of the new 40 is created");
    check(!g.at_call(true, 41, 42, nullptr, &first), "reuse: 41 again, the child of a created entity: created");
    check(!g.at_call(true, 43, 41, nullptr, &first), "reuse: a child of the new 41 is created");
    check(g.at_call(false, 44, 0, &lacking, &first), "reuse: the older reader drops 44 at the call");
    check(g.at_call(true, 45, 44, nullptr, &first), "reuse: and its child");
    check(!g.at_call(true, 44, 0, nullptr, &first) && !g.at_call(true, 46, 44, nullptr, &first),
          "reuse: 44 created again: its children are created");
    check(g.dropped_total() == 4, "reuse: four creates dropped (40, 41, 44, 45)");
}

void calls_while_a_connection_starts() {
    // the reader's thread (the hooks) and the client's connection reset race: no lost update, no torn state (TSan)
    knet::CreateGuard g;
    std::thread reader([&] {
        bool first = false;
        const knet::TemplateGuid lacking = guid(0xE5);
        for (uint32_t i = 1; i < 20000; ++i) {
            if (i % 3 == 0) g.game_dropped(i, &lacking, &first);
            else g.at_call(i % 3 == 1, i, i - 1, &lacking, &first);
        }
    });
    for (int i = 0; i < 200; ++i) {
        g.reset();
        (void)g.missing_templates();
        (void)g.quiet();
    }
    reader.join();
    check(g.missing_templates() <= 1, "concurrent calls and resets leave a consistent state");
}

}  // namespace

int main() {
    older_reader_drops_at_the_call();
    newer_reader_drops_on_its_own_branch();
    unknown_guid_and_reset();
    a_dropped_id_the_server_gives_again();
    calls_while_a_connection_starts();
    std::printf("%s: %d failed\n", g_failed ? "FAILED" : "OK", g_failed);
    return g_failed ? 1 : 0;
}
