// SPDX-License-Identifier: MIT
// gate: binder playerState (rules.*: the build cursor waivers)
// kiln.rules' build cursor waivers (feature rules.cursor; docs/re/rules.md 2.1; docs/kiln/services/rules.md "Building"):
// the bits of the cursor's refusal flags (keen::ecs::CursorFlag) a player's rules waive are cleared where the game
// stores them.
//
// rules/CursorFlags (server 0x9fb20, client 0x29bfb0) computes the flags for both cursor programs: the main checks,
// then bit 0 from the actor state, then bit 12 (MissingMaterials) from the material check, stored with `mov [rbx], edx`.
// The one mid hook (rules/CursorFlagsStored, entry + 0xfa on both executables) is on the instruction right after that
// store, which every path through the function passes; after it the game only adds bit 8 (AreaOccupied, which no rule
// waives) before it returns. rbx holds the flags pointer and rsi the cursor context there (both loaded at the entry,
// callee-saved and not written in between; rules_sigdb_test.py checks this on both executables).
//
// Not at the entry since 0.2.0-dev.31.13. Building Tools (0.34.0) looks this function up by its first 42 bytes, 4 s after
// its DLL loads, once, and then redirects the game's calls to it; Kiln's jump at the entry (installed at load) hid that
// signature, so Building Tools' "overlap objects" stayed off. Kiln now leaves the first 0xfa bytes as the game wrote them
// (they also hold the end of Building Tools' MissingCall signature, at + 0xe2 .. 0xfa), so the two work in either load
// order: Building Tools' redirected calls run the whole function, Kiln's waivers inside it included
// (docs/kiln/engines/README.md "Mods that find game code by its bytes").
//
// Since 0.2.0-dev.32.2 (EMBER #12) two more sites, each its own feature and hook bit, so a build without one keeps the
// others:
//  - rules/CursorFlagsOccupied (entry + 0x252, both executables): right after the collider query's `or [rbx], 0x100`
//    (AreaOccupied), where it and the path without it meet; rbx and rsi are still the flags and the cursor context. The
//    paths that skip the query go to the epilogue with the flags the +0xfa site left (rules_sigdb_test.py).
//  - rules/CursorReported, in the server world's cursor program (server_cursor_no_prediction on the server exe, its hosted
//    copy on the client exe): after both CursorFlags calls the game ORs bits 0, 10, 15 and 8 of the player's game's
//    ClientCursorInput flags into ServerCursor.primaryFlags / secondaryFlags. The hook is on the instruction after the
//    last OR: rax the ServerCursor, rbp + rules/cursor.cctx the cursor context; the flags' offsets are captured from the
//    ORs (rules/cursor.primary, rules/cursor.secondary). A player whose rules waive a reported bit (a game without Kiln,
//    or one whose rules arrived late, still reports it) gets the server's answer the rules say.
//
// The body runs under a structured-exception guard: a fault counts, and the game's flags stand.
#include <windows.h>

#include <atomic>
#include <cstring>
#include <string>

#include "creative.h"
#include "game_bits.h"
#include "kiln_hook.hpp"
#include "safetyhook.hpp"  // safetyhook::Context: the mid handler's register view

namespace kiln_rules_cursor {
namespace {

kiln::MidHook2 h_stored, h_occupied, h_reported;
std::atomic<uint64_t> g_cleared{0}, g_faults{0};
int64_t g_cctx = 0, g_primary = 0, g_secondary = 0;  // rules/cursor.cctx (rbp + it), the ServerCursor's two flag words

void body(uint32_t* flags, void* cctx) {
    KilnRulesPlayer s;
    if (!kiln_rules_bridge::cursor_rules(cctx, &s)) return;
    const uint32_t m = waived(s);
    if (*flags & m) {
        *flags &= ~m;
        g_cleared.fetch_add(1, std::memory_order_relaxed);
    }
}

// The server cursor's two flag words, after the reported bits went in: one rules lookup for both.
void body_reported(uint8_t* cursor, void* cctx) {
    KilnRulesPlayer s;
    if (!kiln_rules_bridge::cursor_rules(cctx, &s)) return;
    const uint32_t m = waived(s);
    bool any = false;
    for (const int64_t at : {g_primary, g_secondary}) {
        auto* flags = reinterpret_cast<uint32_t*>(cursor + at);
        if (*flags & m) {
            *flags &= ~m;
            any = true;
        }
    }
    if (any) g_cleared.fetch_add(1, std::memory_order_relaxed);
}

bool guarded(uint32_t* flags, void* cctx) {
    __try {
        body(flags, cctx);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool guarded_reported(uint8_t* cursor, void* cctx) {
    __try {
        body_reported(cursor, cctx);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

uint32_t waived(const KilnRulesPlayer& s) {
    const kiln_rules_bits::Cursor& b = kiln_rules_bits::g_cursor;  // this build's CursorFlag bits (game_bits.h)
    const uint32_t f = s.flags;
    uint32_t m = 0;
    if (f & KILN_RULES_BUILD_OUTSIDE_BASES) m |= b.outside_zone;
    if (f & KILN_RULES_IGNORE_NO_BUILD_ZONES) m |= b.lenient | b.strict;
    if (f & KILN_RULES_IGNORE_ENEMIES) m |= b.enemies;
    if (f & KILN_RULES_IGNORE_SHROUD) m |= b.in_fog;
    if (f & KILN_RULES_IGNORE_BASE_PERMISSIONS) m |= b.no_permission;
    if (s.build_cost == 0.0f) m |= b.missing_materials;
    if (f & KILN_RULES_IGNORE_TOO_FAR) m |= b.too_far;
    if (f & KILN_RULES_IGNORE_OCCUPIED) m |= b.occupied;
    if (f & KILN_RULES_IGNORE_SURFACE_ANGLE) m |= b.surface_normal;
    if (f & KILN_RULES_IGNORE_TERRAIN_MATERIAL) m |= b.voxel_material;
    if (f & KILN_RULES_IGNORE_WATER) m |= b.in_water;
    return m;
}

// rbx: the flags (u32*), rsi: the cursor context.
void hk_stored(safetyhook::Context& c) {
    auto* flags = reinterpret_cast<uint32_t*>(c.rbx);
    void* cctx = reinterpret_cast<void*>(c.rsi);
    if (flags && cctx && !guarded(flags, cctx)) g_faults.fetch_add(1, std::memory_order_relaxed);
}

// rules/CursorFlagsOccupied: the same registers as at the +0xfa site.
void hk_occupied(safetyhook::Context& c) { hk_stored(c); }

// rules/CursorReported: rax the ServerCursor, rbp + rules/cursor.cctx the cursor context.
void hk_reported(safetyhook::Context& c) {
    auto* cursor = reinterpret_cast<uint8_t*>(c.rax);
    if (!cursor || !c.rbp) return;
    void* cctx = reinterpret_cast<void*>(c.rbp + static_cast<uintptr_t>(g_cctx));
    if (!guarded_reported(cursor, cctx)) g_faults.fetch_add(1, std::memory_order_relaxed);
}

bool install(const KilnApi* api, KilnOwner owner) {
    uintptr_t site = 0;
    constexpr char kSite[] = "rules/CursorFlagsStored";
    if (api->symbol(KilnStr{kSite, sizeof kSite - 1}, &site) != KILN_OK || !site) return false;
    if (!h_stored.install(api, owner, site, &hk_stored, kSite)) {
        kiln_rules_bridge::log(KILN_LOG_ERROR, "hooking the cursor flags' store (rules/CursorFlagsStored) failed");
        return false;
    }
    return true;
}

uint32_t install_late(const KilnApi* api, KilnOwner owner, bool occupied, bool reported, std::string& off) {
    auto note = [&off](const char* s) { off += off.empty() ? s : std::string(", ") + s; };
    auto sym = [api](const char* n, uintptr_t* out) { return api->symbol(KilnStr{n, std::strlen(n)}, out) == KILN_OK && *out; };
    auto cst = [api](const char* n, int64_t* out) { return api->constant(KilnStr{n, std::strlen(n)}, out) == KILN_OK; };
    uint32_t hooks = 0;
    uintptr_t site = 0;
    constexpr char kOccupied[] = "rules/CursorFlagsOccupied", kReported[] = "rules/CursorReported";
    if (occupied && sym(kOccupied, &site)) {
        if (h_occupied.install(api, owner, site, &hk_occupied, kOccupied)) hooks |= KILN_RULES_HOOK_CURSOR_OCCUPIED;
        else kiln_rules_bridge::log(KILN_LOG_ERROR, "hooking the cursor flags' collider query (rules/CursorFlagsOccupied) failed");
    }
    if (!(hooks & KILN_RULES_HOOK_CURSOR_OCCUPIED)) note("not enough free space after the collider query (rules.cursor_occupied)");
    site = 0;
    int64_t cctx = 0, primary = 0, secondary = 0;
    if (reported && sym(kReported, &site) && cst("rules/cursor.cctx", &cctx) && cst("rules/cursor.primary", &primary) &&
        cst("rules/cursor.secondary", &secondary) && cctx > 0 && primary >= 0 && secondary >= 0) {
        g_cctx = cctx, g_primary = primary, g_secondary = secondary;
        if (h_reported.install(api, owner, site, &hk_reported, kReported)) hooks |= KILN_RULES_HOOK_CURSOR_REPORTED;
        else kiln_rules_bridge::log(KILN_LOG_ERROR, "hooking the server cursor's reported flags (rules/CursorReported) failed");
    }
    if (!(hooks & KILN_RULES_HOOK_CURSOR_REPORTED)) note("the refusals a player's game reports (rules.cursor_reported)");
    return hooks;
}

uint64_t cleared() { return g_cleared.load(std::memory_order_relaxed); }
uint64_t faults() { return g_faults.load(std::memory_order_relaxed); }

}  // namespace kiln_rules_cursor
