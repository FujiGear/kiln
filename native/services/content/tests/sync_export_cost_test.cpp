// SPDX-License-Identifier: MIT
// host10s (fafawanji's report, 2026-12-03): what the content sync's export costs on the world tick at the size many mods give, and
// (once the export revision exists) that the revision moves for a change of what the export holds and for nothing else.
// The export (packs.cpp export_changes_json) runs over the real store (store.cpp) on a made-up game memory: N item fields that a
// code owner changed, as mods' changes look in the store. -O2, no sanitizers (sync_export_cost_test.sh), so the times are a
// release build's; they are printed, not checked (the host is not the game's PC): the managed half of the cost is
// Kiln.Contract.Tests' ContentSyncTickCostTests.
#define main registry_live_suite_main
#include "registry_live_test.cpp"
#undef main

#include <chrono>

namespace kc {
std::string ref_text(const uint8_t g[16]) { return guid_text(g); }
bool read_recipe_stacks(const Entry& e, uint32_t which, std::vector<KilnContentStack>* out) {
    const uintptr_t header = e.addr + (which == KILN_CONTENT_INPUTS ? RL.input : RL.output);
    int32_t offset = 0; uint32_t count = 0;
    if (!rdv(header, offset) || !rdv(header + 4, count) || count > 256) return false;
    out->clear();
    for (uint32_t i = 0; i < count; ++i) {
        const uintptr_t p = header + offset + i * (which == KILN_CONTENT_INPUTS ? RL.in_stride : RL.out_stride);
        KilnContentStack s{};
        if (which == KILN_CONTENT_INPUTS) {
            if (!rdv(p + RL.in_item, s.item) || !rdv(p + RL.in_count, s.count) || !rdv(p + RL.in_cat, s.category)) return false;
        } else if (!rdv(p + RL.out_item, s.item) || !rdv(p + RL.out_count, s.count)) return false;
        out->push_back(s);
    }
    return true;
}
}  // namespace kc

namespace {
// Bench items: 4 fields each (maxStackSize, rarity, dmgMod, speedMod: the made-up schema's first four, offsets 0..12), 16 bytes
// apart from kBenchAt up to the near memory (1 << 19): room for 10,000 items.
constexpr size_t kBenchAt = 0x58000;
constexpr uint32_t kBenchId = 0x2000000;
constexpr KilnOwner kMod = 4242;
std::vector<std::string> g_bench_names;

// A world with `items` changed items (4 fields each): every field a code owner's layer, flushed.
void bench_world(size_t items) {
    world();
    Registry& I = g_regs[KILN_CONTENT_ITEMS];
    g_bench_names.clear();
    for (size_t i = 0; i < items; ++i) g_bench_names.push_back("Bench_Item_" + std::to_string(i) + "_Furniture_Decoration");
    for (size_t i = 0; i < items; ++i) {
        uint8_t guid[16] = {0xBE, 0x4C};
        std::memcpy(guid + 4, &i, sizeof i);
        const size_t at = kBenchAt + i * 16;
        add_entry(I, static_cast<uint32_t>(kBenchId + i), g_bench_names[i].c_str(), at, guid);
        mem<uint32_t>(at, 20), mem<uint32_t>(at + 4, 1), mem<float>(at + 8, 1.0f), mem<float>(at + 12, 1.0f);
    }
    for (size_t i = 0; i < items; ++i) {
        const size_t at = kBenchAt + i * 16;
        const uint32_t id = static_cast<uint32_t>(kBenchId + i);
        const uint32_t stack = 999, rarity = 3;
        const float dmg = 1.25f, speed = 0.9f;
        store_put(kMod, next_code_seq(), KILN_CONTENT_ITEMS, id, 0, -1, A(at), 4, reinterpret_cast<const uint8_t*>(&stack), "bench");
        store_put(kMod, next_code_seq(), KILN_CONTENT_ITEMS, id, 1, -1, A(at + 4), 4, reinterpret_cast<const uint8_t*>(&rarity), "bench");
        store_put(kMod, next_code_seq(), KILN_CONTENT_ITEMS, id, 2, -1, A(at + 8), 4, reinterpret_cast<const uint8_t*>(&dmg), "bench");
        store_put(kMod, next_code_seq(), KILN_CONTENT_ITEMS, id, 3, -1, A(at + 12), 4, reinterpret_cast<const uint8_t*>(&speed), "bench");
    }
    std::string err;
    store_flush(&err);
    check(err.empty(), "bench layers written: " + err);
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// The median of `reps` timed calls of fn, in ms.
template <class F>
double median_ms(int reps, F&& fn) {
    std::vector<double> t;
    for (int r = 0; r < reps; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        t.push_back(ms_since(t0));
    }
    std::sort(t.begin(), t.end());
    return t[t.size() / 2];
}

// The export at the sizes of fafawanji's runs (fields as the content sync counts them): what every 10-second export of an unchanged
// server paid on the world tick before host10s, natively, before any of the managed work on its text.
void export_cost_at_mod_sizes() {
    struct Size { const char* what; size_t fields; };
    const Size sizes[] = {{"no mods", 0}, {"2 mods", 2200}, {"3 mods", 3300}, {"18 mods", 20000}, {"18 mods, a bigger world", 40000}};
    std::printf("sync-export-cost: native export_changes (items), median of 7 at -O2:\n");
    for (const Size& s : sizes) {
        bench_world(s.fields / 4);
        uint32_t fields = 0;
        std::string doc;
        const double ms = median_ms(7, [&] { doc = export_changes_json(0, &fields); });
        check(fields == s.fields / 4 * 4, std::string(s.what) + ": every changed field exported");
        std::printf("  %-24s %6zu fields %8.1f KiB %8.2f ms export_changes\n", s.what, static_cast<size_t>(fields), doc.size() / 1024.0, ms);
    }
}
}  // namespace

int main() {
    std::vector<std::string> errors;
    g_regmap = std::make_shared<registry::map::RegMap>();
    if (!registry::map::load_dir(KILN_REGMAP_DIR, "server", "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", g_regmap.get(), &errors)) return 1;
    try {
        export_cost_at_mod_sizes();
        std::printf("sync-export-cost-test: %d checks passed\n", checks);
        return 0;
    } catch (const std::exception& e) { std::printf("sync-export-cost-test: FAIL %s (%d checks passed)\n", e.what(), checks); return 1; }
}
