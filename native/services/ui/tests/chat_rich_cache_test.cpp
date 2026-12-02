// SPDX-License-Identifier: MIT
// The rich lines' cache, pins, crash guard, switches, Caps flags and the game's text hash (chat_rich_cache.h).
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "../chat_rich_cache.h"

using namespace kui::chat_rich;

static int g_checks = 0;
#define CHECK(x)                                                                    \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

static std::shared_ptr<Entry> entry(uint32_t id, const char* text = "x") {
    auto e = std::make_shared<Entry>();
    e->line.id = id;
    Node n;
    n.text = text;
    e->line.nodes.push_back(n);
    return e;
}

int main() {
    // ---- cache: one link, ids, replace, expiry, cap ----
    {
        Cache c;
        c.put(1, entry(0x80000001u), 1000);
        CHECK(c.link() == 1 && c.size() == 1);
        CHECK(c.find(0x80000001u, 1000) && !c.find(0x80000002u, 1000));
        c.put(1, entry(0x80000001u, "new"), 2000);  // the same id again: the latest wins
        CHECK(c.size() == 1 && c.find(0x80000001u, 2000)->line.nodes[0].text == "new");
        c.put(2, entry(0x80000005u), 3000);         // another link forgets the old one's lines
        CHECK(c.link() == 2 && c.size() == 1 && !c.find(0x80000001u, 3000) && c.find(0x80000005u, 3000));
        CHECK(c.find(0x80000005u, 3000 + kCacheMs));          // ten minutes on the dot: kept
        CHECK(!c.find(0x80000005u, 3001 + kCacheMs) && c.size() == 0);  // older: forgotten
        c.reset(7);
        CHECK(c.link() == 7 && c.size() == 0);
        for (uint32_t i = 0; i < kCacheLines + 10; ++i) c.put(7, entry(0x80000000u | i), 5000 + i);
        CHECK(c.size() == kCacheLines);
        CHECK(!c.find(0x80000000u, 6000) && !c.find(0x80000009u, 6000) && c.find(0x8000000Au, 6000));  // oldest went
        c.put(7, entry(0x8000000Au, "again"), 7000);  // replacing moves it to the newest: not the next to go
        c.put(7, entry(0x90000000u), 7001);
        CHECK(c.find(0x8000000Au, 7002) && !c.find(0x8000000Bu, 7002));
        c.put(7, nullptr, 8000);
        CHECK(c.size() == kCacheLines);
    }
    // ---- pins keep an entry alive for kPinFrames frames after the cache forgot it ----
    {
        Cache c;
        Pins p;
        c.put(1, entry(0x80000001u), 0);
        std::weak_ptr<Entry> weak = c.find(0x80000001u, 0);
        p.hold(c.find(0x80000001u, 0));
        c.reset(2);
        for (size_t f = 0; f + 1 < kPinFrames; ++f) {
            p.frame();
            CHECK(!weak.expired());
        }
        p.frame();
        CHECK(weak.expired() && p.held() == 0);
    }
    // ---- prepare: built once, the root colour also on a line whose markup failed ----
    {
        Vocabulary v;
        add_tag(v, "b", "bold");
        auto e = entry(0x80000001u, "Hello <you>");
        e->line.nodes[0].colour = 0x01123456u;
        BuildOptions o;
        o.line_colour = true;
        prepare(*e, v, o);
        CHECK(e->built && e->ok && e->markup == "Hello \\<you>" && e->line_colour && e->rgb == 0x123456);
        CHECK(e->hash == text_hash(e->markup.data(), e->markup.size()));
        const std::string before = e->markup;
        e->line.nodes[0].text = "changed";
        prepare(*e, v, o);  // never rebuilt
        CHECK(e->markup == before);
        auto empty = entry(0x80000002u, "");
        empty->line.nodes[0].colour = 0x0200000Cu;
        prepare(*empty, v, o);
        CHECK(empty->built && !empty->ok && empty->markup.empty() && empty->line_colour && empty->rgb == 0xFF5555);
    }
    // ---- a parser fault must stop cached extension markup without invalidating its borrowed bytes ----
    {
        Vocabulary v;
        add_tag(v, "b", "bold");
        CHECK(add_extension(v, "orangeText", "namedStyles/orangeText/orangeText"));
        v.styles.back().colour = true;
        v.styles.back().rgb = 0xFF8800;
        v.colours = v.extensions = true;
        auto e = entry(0x80000003u, "orange");
        e->line.nodes[0].colour = 0x01FF8800u;
        BuildOptions o;
        prepare(*e, v, o);
        CHECK(e->ok && e->markup == "<orangeText>orange</style>");
        const char* borrowed = e->markup.data();
        v.extensions = false;  // the extension lookup is no longer reachable after a fault
        prepare(*e, v, o);
        CHECK(!e->ok && e->markup.data() == borrowed && e->markup == "<orangeText>orange</style>");
        auto plain = entry(0x80000004u, "plain");
        prepare(*plain, v, o);
        CHECK(plain->ok && plain->markup == "plain");
        v.extensions = true;  // the immutable published vocabulary stays unchanged when the hook faults
        auto cached = entry(0x80000005u, "orange");
        cached->line.nodes[0].colour = 0x01FF8800u;
        prepare(*cached, v, o);
        CHECK(cached->ok && cached->extensions);
        const char* held = cached->markup.data();
        o.extensions = false;
        prepare(*cached, v, o);
        CHECK(!cached->ok && cached->markup.data() == held);
        auto fresh = entry(0x80000006u, "orange");
        fresh->line.nodes[0].colour = 0x01FF8800u;
        prepare(*fresh, v, o);
        CHECK(fresh->ok && !fresh->extensions && fresh->markup == "<b>orange</b>");
        prepare(*plain, v, o);
        CHECK(plain->ok && plain->markup == "plain");
    }
    // ---- the crash guard ----
    {
        Guard g;
        CHECK(guard_begin(g));    // the first substituted line: write the marker
        CHECK(!guard_begin(g));   // already on the disk
        for (uint32_t f = 1; f < kTrialFrames; ++f) {
            CHECK(!guard_frame(g));
            guard_begin(g);
        }
        CHECK(guard_frame(g) && g.passed && !g.on_disk);  // 48 frames drew: the marker goes, the trial passed
        CHECK(!guard_begin(g) && !guard_frame(g) && !guard_exit(g));
    }
    {
        Guard g;
        CHECK(guard_begin(g));
        CHECK(!guard_frame(g));                 // a busy frame
        for (uint32_t f = 1; f < kIdleFrames; ++f) CHECK(!guard_frame(g));
        CHECK(guard_frame(g) && !g.on_disk);    // 8 idle frames: the marker goes, the trial goes on
        CHECK(!g.passed && g.frames == 1);
        CHECK(guard_begin(g));                  // the next line writes it again
        CHECK(guard_exit(g) && !guard_exit(g)); // an orderly exit clears it
        Guard never;
        CHECK(!guard_exit(never));
        for (int i = 0; i < 100; ++i) CHECK(!guard_frame(never));
    }
    // ---- switches and Caps flags ----
    CHECK(switch_on(-1, true) && !switch_on(-1, false) && switch_on(1, false) && !switch_on(0, true));
    CHECK(features(true, true) == (kFeatureRich | kFeatureLineColour) && features(true, false) == kFeatureRich);
    CHECK(features(false, true) == 0 && features(false, false) == 0);
    // ---- the game's text hash: FNV-1a 64, bytes sign-extended ----
    CHECK(text_hash("", 0) == 0xcbf29ce484222325ull);
    CHECK(text_hash("a", 1) == 0xaf63dc4c8601ec8cull);  // ASCII: plain FNV-1a 64
    {
        const char e[] = "\xC3\xA9";
        uint64_t h = 0xcbf29ce484222325ull;
        for (int i = 0; i < 2; ++i) {
            h ^= 0xFFFFFFFFFFFFFF00ull | static_cast<uint8_t>(e[i]);  // a byte >= 0x80 sign-extends
            h *= 0x100000001b3ull;
        }
        CHECK(text_hash(e, 2) == h);
    }
    std::printf("chat_rich_cache_test: %d checks passed\n", g_checks);
    return 0;
}
