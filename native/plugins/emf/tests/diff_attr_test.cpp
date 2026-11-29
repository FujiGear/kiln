// SPDX-License-Identifier: MIT
// kiln-emf's diff attribution (src/diff_attr.h; dev.32 round 3, lane G5b, owner answer Q5) over a fake world: components
// are byte arrays, the mod writes them in place as an EMF mod does through get_component's pointer.
//   changed / unchanged / repeated gets / one span from the first to the last changed byte / over the component and byte
//   budgets / a nested callback's change stays the inner mod's / a component gone at the end is skipped.
// tests/run.sh builds it (ASan/UBSan, no game, no Wine).
#include "diff_attr.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
int g_pass = 0, g_fail = 0;
void check(bool ok, const std::string& what) {
    (ok ? g_pass : g_fail)++;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
}

bool g_unreadable = false;
uintptr_t g_gone = 0;
bool read_plain(void* dst, uintptr_t src, size_t n) {
    if (g_unreadable || (g_gone && src == g_gone)) return false;
    std::memcpy(dst, reinterpret_cast<const void*>(src), n);
    return true;
}
uintptr_t at(std::vector<uint8_t>& c) { return reinterpret_cast<uintptr_t>(c.data()); }

struct Noted {
    uintptr_t addr = 0;
    uint32_t len = 0, hash = 0, entity = 0;
    std::vector<uint8_t> before, after;
};
}  // namespace

int main() {
    using kemf::diff::Frame;
    using kemf::diff::Span;
    // a fake world: three components of three entities
    std::vector<uint8_t> transform(56, 0x10), health(16, 0x20), scale(12, 0x30);
    {
        Frame f;
        check(f.track(at(transform), 56, 0xAAAA, 7, read_plain) && f.track(at(health), 16, 0xBBBB, 8, read_plain) &&
                  f.track(at(transform), 56, 0xAAAA, 7, read_plain),
              "the first get of a component copies it; a second get of it is a lookup");
        check(f.tracked() == 2 && f.bytes() == 72, "two components tracked, 72 bytes copied");
        // the mod writes health's bytes 4..7 in place and leaves the transform alone
        const float hp = 42.5f;
        std::memcpy(health.data() + 4, &hp, 4);
        std::vector<Noted> got;
        const uint32_t spans = f.finish(read_plain, [&](const Span& s) {
            Noted n;
            n.addr = s.entry->addr + s.off, n.len = s.len, n.hash = s.entry->hash, n.entity = s.entry->entity;
            n.before.assign(s.before, s.before + s.len);
            n.after.assign(s.after, s.after + s.len);
            got.push_back(n);
        });
        check(spans == 1 && got.size() == 1, "changed: one span; unchanged: none");
        check(got.size() == 1 && got[0].addr == at(health) + 4 && got[0].len == 4 && got[0].hash == 0xBBBB && got[0].entity == 8,
              "the span is the changed bytes, named by the component's hash and entity");
        check(got.size() == 1 && got[0].before == std::vector<uint8_t>(4, 0x20) && std::memcmp(got[0].after.data(), &hp, 4) == 0,
              "before: the bytes at the first get; after: now");
    }
    {
        // two changes far apart in one component: one span from the first changed byte to the last
        Frame f;
        f.track(at(transform), 56, 1, 1, read_plain);
        transform[2] = 0x99;
        transform[50] = 0x98;
        std::vector<std::pair<uint32_t, uint32_t>> got;
        f.finish(read_plain, [&](const Span& s) { got.push_back({s.off, s.len}); });
        check(got.size() == 1 && got[0].first == 2 && got[0].second == 49, "one span per component: first to last changed byte");
    }
    {
        // over budget: 256 components, then the 257th is not tracked; a component over the byte budget is not either
        std::vector<std::vector<uint8_t>> many(300, std::vector<uint8_t>(8, 0));
        Frame f;
        uint32_t ok = 0;
        for (auto& c : many) ok += f.track(at(c), 8, 2, 2, read_plain);
        check(ok == kemf::diff::kMaxComponents && f.over == 300 - kemf::diff::kMaxComponents && f.over_bytes == 8 * (300 - kemf::diff::kMaxComponents),
              "over the 256-component budget: the rest are counted, not tracked");
        many[299][0] = 1;  // a write to an untracked one: best effort, not attributed
        many[0][0] = 1;
        uint32_t n = f.finish(read_plain, [](const Span&) {});
        check(n == 1, "only the tracked component's change is attributed");
        Frame g;
        std::vector<uint8_t> big(kemf::diff::kMaxBytes + 1, 0);
        check(!g.track(at(big), static_cast<uint32_t>(big.size()), 3, 3, read_plain) && g.over == 1, "a component over 64 KiB is not tracked");
        std::vector<uint8_t> fits(kemf::diff::kMaxBytes - 8, 0);
        check(g.track(at(fits), static_cast<uint32_t>(fits.size()), 3, 3, read_plain) && g.track(at(scale), 8, 4, 4, read_plain) &&
                  !g.track(at(health), 16, 5, 5, read_plain),
              "the byte budget counts what is copied (64 KiB per callback)");
    }
    {
        // a callback inside a callback: the inner mod's change is the inner one's only
        std::vector<uint8_t> c(16, 0);
        Frame outer, inner;
        outer.track(at(c), 16, 6, 6, read_plain);
        c[0] = 1;  // the outer mod's own write before the inner callback
        inner.track(at(c), 16, 6, 6, read_plain);
        c[8] = 2;  // the inner mod's write
        uint32_t inner_spans = inner.finish(read_plain, [&](const Span& s) {
            check(s.off == 8 && s.len == 1 && s.after[0] == 2, "the inner callback's span is its own write");
            outer.refresh(s.entry->addr + s.off, s.before, s.after, s.len);
        });
        std::vector<std::pair<uint32_t, uint32_t>> got;
        outer.finish(read_plain, [&](const Span& s) { got.push_back({s.off, s.len}); });
        check(inner_spans == 1 && got.size() == 1 && got[0].first == 0 && got[0].second == 1,
              "the outer callback is attributed only its own write, not the inner one's");
    }
    {
        // review of G5b: the inner span runs from its first changed byte to its last, so it can enclose a byte the OUTER mod
        // changed before the inner callback (the inner copy already held that write). The outer copy may only take the bytes
        // the inner callback changed; refreshing the whole span hid the outer mod's own write from it (never attributed,
        // never reverted)
        std::vector<uint8_t> c(16, 0);
        Frame outer, inner;
        outer.track(at(c), 16, 6, 6, read_plain);
        c[5] = 1;  // the outer mod's own write before the inner callback
        inner.track(at(c), 16, 6, 6, read_plain);
        c[0] = 2, c[10] = 3;  // the inner mod's writes around it: its span is bytes 0..10
        inner.finish(read_plain, [&](const Span& s) {
            check(s.off == 0 && s.len == 11, "the inner span encloses the outer mod's byte 5");
            outer.refresh(s.entry->addr + s.off, s.before, s.after, s.len);
        });
        std::vector<std::pair<uint32_t, uint32_t>> got;
        std::vector<uint8_t> was, now;
        outer.finish(read_plain, [&](const Span& s) {
            got.push_back({s.off, s.len});
            was.assign(s.before, s.before + s.len), now.assign(s.after, s.after + s.len);
        });
        check(got.size() == 1 && got[0].first == 5 && got[0].second == 1 && was == std::vector<uint8_t>{0} && now == std::vector<uint8_t>{1},
              "the outer callback keeps its own write inside the inner span (byte 5, 0 -> 1), and nothing of the inner one's");
    }
    {
        // a component gone (unreadable) at the callback's end: nothing to attribute; reset starts empty
        std::vector<uint8_t> c(8, 0);
        Frame f;
        f.track(at(c), 8, 7, 7, read_plain);
        c[1] = 9;
        g_gone = at(c);
        check(f.finish(read_plain, [](const Span&) {}) == 0, "a component that cannot be read at the end is skipped");
        g_gone = 0;
        g_unreadable = true;
        Frame g;
        check(!g.track(at(c), 8, 7, 7, read_plain) && g.tracked() == 0 && g.bytes() == 0, "an unreadable component is not tracked");
        g_unreadable = false;
        f.reset();
        check(f.empty() && f.bytes() == 0 && f.over == 0 && f.track(at(c), 8, 7, 7, read_plain), "reset: a frame for the next callback");
        check(!f.track(0, 8, 1, 1, read_plain) && !f.track(at(c) + 1, 0, 1, 1, read_plain), "no address or no size: not tracked");
    }
    {
        // the cost (G5b's per-tick number): one callback that reads 10,000 components of 56 bytes (256 tracked, the rest over
        // the budget) and writes none, and one that tracks 256 and changes 16
        std::vector<std::vector<uint8_t>> world(10000, std::vector<uint8_t>(56, 7));
        Frame f;
        const int rounds = 200;
        auto t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < rounds; ++r) {
            f.reset();
            for (auto& c : world) f.track(at(c), 56, 9, 9, read_plain);
            f.finish(read_plain, [](const Span&) {});
        }
        const double scan_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / rounds;
        uint32_t noted = 0;
        t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < rounds; ++r) {
            f.reset();
            for (int i = 0; i < 256; ++i) f.track(at(world[i]), 56, 9, 9, read_plain);
            for (int i = 0; i < 16; ++i) world[i * 16][r % 56] ^= 1;
            noted += f.finish(read_plain, [](const Span&) {});
        }
        const double write_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / rounds;
        std::printf("cost: a callback reading 10,000 components %.1f us; tracking 256 and changing 16 %.1f us (%u spans)\n", scan_us, write_us,
                    noted / rounds);
        check(noted == 16u * rounds, "the cost run notes every changed component");
    }
    std::printf("diff_attr_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
