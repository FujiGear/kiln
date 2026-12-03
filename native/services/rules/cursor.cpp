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

#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <string>

#include "altar_placement.h"
#include "creative.h"
#include "game_bits.h"
#include "kiln_hook.hpp"
#include "safetyhook.hpp"  // safetyhook::Context: the mid handler's register view

namespace kiln_rules_cursor {
namespace {

kiln::MidHook2 h_stored, h_occupied, h_reported;
std::atomic<uint64_t> g_cleared{0}, g_faults{0};
int64_t g_cctx = 0, g_primary = 0, g_secondary = 0;  // rules/cursor.cctx (rbp + it), the ServerCursor's two flag words

// Layout checked by sigdb on each build. The coverage reads run within the same Access that the game uses to
// check placement or removal. Only coverage and rules are copied forward; no borrowed zone or item holds survive.
struct AltarLayout {
    int64_t zone_list = 0, zones_offset = 0, bounds_offset = 0, item_offset = 0;
    int64_t helper_return = 0, caller_stack = 0;
    int64_t removal_zones_offset = 0, registry_offset = 0, target_item = 0, target_point = 0, removal_result = 0;
    int64_t target_handle = 0, target_kind = 0;
    size_t altar_slot = 0, placed_entity = 0, voxel_object = 0, terrain_object = 0;
    uintptr_t cursor_main_return = 0;
};
AltarLayout g_altar;
kiln::MidHook2 h_altar_capture, h_altar_final, h_altar_removal;
std::atomic<bool> g_altar_placement{false};
using FindItem = const uint8_t* (__fastcall*)(uint32_t, const void*);
FindItem g_find_item = nullptr;

struct Base {
    altar::Bounds bounds;
    uint8_t id[16];
    uint32_t entity;
    uint8_t shape, owner_kind, abandoned, spare;
};
static_assert(sizeof(Base) == 72 && offsetof(Base, shape) == 0x44 && offsetof(Base, abandoned) == 0x46); // kiln-game-value: sigdb build/zone.stride and tools/area.* checked before installing either hook
struct List { const uint8_t* data; uint64_t count; };

template<class T> T read(const void* address) {
    T value;
    std::memcpy(&value, address, sizeof value);
    return value;
}

altar::Coverage coverage(const uint8_t* zones, const altar::Bounds& bounds) {
    using enum altar::Coverage;
    if (!zones || !bounds.ordered()) return Unknown;
    const auto list = read<List>(zones + g_altar.zone_list);
    if (list.count > 4096 || (list.count && !list.data)) return Unknown;
    for (uint64_t i = 0; i < list.count; ++i) {
        const auto* at = list.data + i * sizeof(Base);
        const auto base = read<Base>(at);
        if (base.shape != 0 || base.abandoned || !base.bounds.ordered() || !base.bounds.contains(bounds))
            continue;
        const auto again = read<Base>(at);
        const auto now = read<List>(zones + g_altar.zone_list);
        return now.data == list.data && now.count == list.count && std::memcmp(&base, &again, sizeof base) == 0
            ? Inside : Unknown;
    }
    const auto now = read<List>(zones + g_altar.zone_list);
    return now.data == list.data && now.count == list.count ? Outside : Unknown;
}

enum class ItemKind { Other, Prop, Voxel };

bool has_reference(const uint8_t* field) {
    const auto id = read<std::array<uint64_t, 2>>(field);
    return id[0] || id[1];
}

ItemKind kind_of(const uint8_t* item) {
    if (!item || item[g_altar.altar_slot]) return ItemKind::Other;
    if (has_reference(item + g_altar.voxel_object) || has_reference(item + g_altar.terrain_object)) return ItemKind::Voxel;
    return has_reference(item + g_altar.placed_entity) ? ItemKind::Prop : ItemKind::Other;
}

struct Evaluation {
    uintptr_t frame = 0, flags = 0, context = 0, query = 0;
    altar::Coverage covered = altar::Coverage::Unknown;
    bool vanilla_outside = true; // a failed or missed vanilla observation cannot make any waiver eligible
};
thread_local Evaluation candidate;

struct ReportedWaiver { uintptr_t flags = 0; uint32_t mask = 0; bool force_outside = false; };
struct CursorCall {
    uintptr_t frame = 0, context = 0;
    std::array<ReportedWaiver, 2> actions{};
};
thread_local CursorCall reported;

// Both cursor programs: the main checks' bounds live in the helper's frame. Accept only the expected immediate caller.
// Its frame at the call site is restored after the helper: rbp + 0x158 holds the return address, followed by that frame.
void capture(const safetyhook::Context& c) {
    if (!c.rbp || !c.r13 || !c.rdi || !c.rsi ||
        read<uintptr_t>(reinterpret_cast<void*>(c.rbp + g_altar.helper_return)) != g_altar.cursor_main_return) return;
    KilnRulesPlayer s;
    auto* ctx = reinterpret_cast<uint8_t*>(c.rsi);
    if (!kiln_rules_bridge::cursor_rules(ctx, &s) || !s.active_altar_placement) return;
    const auto* query = reinterpret_cast<const uint8_t*>(c.r13);
    if (kind_of(read<const uint8_t*>(query + g_altar.item_offset)) == ItemKind::Other) return;
    const auto bounds = read<altar::Bounds>(reinterpret_cast<void*>(c.rbp + g_altar.bounds_offset));
    const auto* zones = read<const uint8_t*>(ctx + g_altar.zones_offset);
    candidate = {c.rbp + g_altar.helper_return + sizeof(uintptr_t), c.rdi, c.rsi, c.r13, coverage(zones, bounds)};
}

void hk_altar_capture(safetyhook::Context& c) {
    if (!g_altar_placement.load(std::memory_order_acquire)) return;
    candidate = {};
    if (!kiln_rules_bridge::any_altar_rules()) return;
    __try { capture(c); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_faults.fetch_add(1, std::memory_order_relaxed); }
}

bool matches(const Evaluation& e, const safetyhook::Context& c) {
    return e.flags && e.flags == c.rbx && e.context == c.rsi && e.query == c.rdi && e.frame == c.rsp;
}

void stage_reported(uintptr_t frame, uintptr_t ctx, uintptr_t flags, uint32_t mask = 0, bool force_outside = false) {
    if (reported.frame != frame || reported.context != ctx) reported = {frame, ctx, {}};
    for (auto& action : reported.actions) {
        if (!action.flags || action.flags == flags) {
            action = {flags, mask, force_outside};
            return;
        }
    }
    // More than two evaluations implies a different caller contract. Drop both pending waivers.
    reported = {};
}

void final(const safetyhook::Context& c, const Evaluation& e) {
    // CursorFlags' CallerStack = its epilogue rsp + 0x140 locals + 3 pushed registers + return address.
    const uintptr_t caller_frame = c.rsp + g_altar.caller_stack;
    // Clear any prior result for this flags word even when the new evaluation could not establish coverage.
    if (reported.frame == caller_frame && reported.context == c.rsi) stage_reported(caller_frame, c.rsi, c.rbx);
    if (!matches(e, c)) return;
    KilnRulesPlayer s;
    if (!kiln_rules_bridge::cursor_rules(reinterpret_cast<void*>(c.rsi), &s) || !s.active_altar_placement) return;
    const auto& b = kiln_rules_bits::g_cursor;
    auto* flags = reinterpret_cast<uint32_t*>(c.rbx);
    const uint32_t before = *flags;
    const uint32_t after = altar::apply(before, s.active_altar_placement, e.covered, e.vanilla_outside, b);
    if (after != before) {
        *flags = after;
        if (before & ~after) g_cleared.fetch_add(1, std::memory_order_relaxed);
    }
    if (before & (b.invalid | b.disabled)) return;
    if (e.covered == altar::Coverage::Outside && (s.active_altar_placement & KILN_RULES_ALTAR_REQUIRE_FULL_COVERAGE)) {
        stage_reported(caller_frame, c.rsi, c.rbx, 0, true);
    } else if (e.covered == altar::Coverage::Inside && !e.vanilla_outside && !(before & b.outside_zone)) {
        const uint32_t mask = altar::waived(s.active_altar_placement, b) & (b.occupied | b.surface_normal);
        stage_reported(caller_frame, c.rsi, c.rbx, mask);
    }
}

void hk_altar_final(safetyhook::Context& c) {
    if (!g_altar_placement.load(std::memory_order_acquire)) return;
    const auto e = candidate;
    candidate = {};
    if (!e.flags && !reported.frame) return;
    __try { final(c, e); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_faults.fetch_add(1, std::memory_order_relaxed); }
}

void removal(const safetyhook::Context& c) {
    if (!c.rsp || !c.rdi || !c.rsi) return;
    auto* result = reinterpret_cast<uint8_t*>(c.rsp + g_altar.removal_result);
    if (!*result) return;
    KilnRulesPlayer s;
    auto* ctx = reinterpret_cast<uint8_t*>(c.rdi);
    if (!kiln_rules_bridge::cursor_rules(ctx, &s) || !(s.flags & KILN_RULES_IGNORE_ACTIVE_ALTAR_REMOVAL)) return;
    auto* target = reinterpret_cast<const uint8_t*>(c.rsi);
    if (!read<uint64_t>(target + g_altar.target_handle)) return;
    const auto type = target[g_altar.target_kind];
    const auto item_id = read<uint32_t>(target + g_altar.target_item);
    if (type > 1 || !item_id) return;
    const auto point = read<std::array<int64_t, 3>>(target + g_altar.target_point);
    const altar::Bounds bounds{{point[0], point[1], point[2]}, {point[0], point[1], point[2]}};
    if (coverage(read<const uint8_t*>(ctx + g_altar.removal_zones_offset), bounds) != altar::Coverage::Inside) return;
    const auto* registry = read<const void*>(ctx + g_altar.registry_offset);
    if (!registry) return;
    const auto item = kind_of(g_find_item(item_id, registry));
    if ((type == 0 && item == ItemKind::Prop) || (type == 1 && item == ItemKind::Voxel)) *result = 0;
}

void hk_altar_removal(safetyhook::Context& c) {
    if (!kiln_rules_bridge::any_altar_rules()) return;
    __try { removal(c); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_faults.fetch_add(1, std::memory_order_relaxed); }
}

void body(uint32_t* flags, void* cctx, const safetyhook::Context* stored) {
    if (stored && matches(candidate, *stored)) candidate.vanilla_outside = (*flags & kiln_rules_bits::g_cursor.outside_zone) != 0;
    KilnRulesPlayer s;
    if (!kiln_rules_bridge::cursor_rules(cctx, &s)) return;
    const uint32_t m = waived(s);
    if (*flags & m) {
        *flags &= ~m;
        g_cleared.fetch_add(1, std::memory_order_relaxed);
    }
}

// The server cursor's two flag words, after the reported bits went in: one rules lookup for both.
void body_reported(uint8_t* cursor, void* cctx, const CursorCall& call) {
    KilnRulesPlayer s;
    if (!kiln_rules_bridge::cursor_rules(cctx, &s)) return;
    const uint32_t global = waived(s);
    const auto& b = kiln_rules_bits::g_cursor;
    const uint32_t scoped = altar::waived(s.active_altar_placement, b);
    bool any = false;
    for (const int64_t at : {g_primary, g_secondary}) {
        auto* flags = reinterpret_cast<uint32_t*>(cursor + at);
        uint32_t m = global;
        for (const auto& action : call.actions) {
            if (action.flags != reinterpret_cast<uintptr_t>(flags)) continue;
            if (action.force_outside && (s.active_altar_placement & KILN_RULES_ALTAR_REQUIRE_FULL_COVERAGE))
                m &= ~b.outside_zone;
            if (!(*flags & (b.invalid | b.disabled | b.outside_zone))) m |= action.mask & scoped;
        }
        if (*flags & m) {
            *flags &= ~m;
            any = true;
        }
    }
    if (any) g_cleared.fetch_add(1, std::memory_order_relaxed);
}

bool guarded(uint32_t* flags, void* cctx, const safetyhook::Context* stored) {
    __try {
        body(flags, cctx, stored);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool guarded_reported(uint8_t* cursor, void* cctx, const CursorCall& call) {
    __try {
        body_reported(cursor, cctx, call);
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
void apply_global(safetyhook::Context& c, const safetyhook::Context* stored) {
    auto* flags = reinterpret_cast<uint32_t*>(c.rbx);
    void* cctx = reinterpret_cast<void*>(c.rsi);
    if (flags && cctx && !guarded(flags, cctx, stored)) g_faults.fetch_add(1, std::memory_order_relaxed);
}

// rules/CursorFlagsOccupied: the same registers as at the +0xfa site.
void hk_stored(safetyhook::Context& c) { apply_global(c, &c); }
void hk_occupied(safetyhook::Context& c) { apply_global(c, nullptr); }

// rules/CursorReported: rax the ServerCursor, rbp + rules/cursor.cctx the cursor context.
void hk_reported(safetyhook::Context& c) {
    const auto call = reported;
    reported = {};
    auto* cursor = reinterpret_cast<uint8_t*>(c.rax);
    if (!cursor || !c.rbp) return;
    void* cctx = reinterpret_cast<void*>(c.rbp + static_cast<uintptr_t>(g_cctx));
    const bool match = call.frame == c.rsp && call.context == reinterpret_cast<uintptr_t>(cctx);
    if (!guarded_reported(cursor, cctx, match ? call : CursorCall{})) g_faults.fetch_add(1, std::memory_order_relaxed);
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

uint32_t install_altar(const KilnApi* api, KilnOwner owner, const KilnTypesApi* types, bool stored, bool reported_hook) {
    auto sym = [api](const char* n, uintptr_t* out) { return api->symbol(KilnStr{n, std::strlen(n)}, out) == KILN_OK && *out; };
    auto cst = [api](const char* n, int64_t* out) { return api->constant(KilnStr{n, std::strlen(n)}, out) == KILN_OK; };
    auto is = [&cst](const char* n, int64_t expected) {
        int64_t offset = -1;
        return cst(n, &offset) && offset == expected;
    };
    auto feature = [api](const char* n) { return api->feature(KilnStr{n, std::strlen(n)}); };
    if (!types || !types->type_field || !cst("tools/area.bases", &g_altar.zone_list) || g_altar.zone_list <= 0 ||
        !is("tools/area.count", g_altar.zone_list + offsetof(List, count)) ||
        !is("tools/area.shape", offsetof(Base, shape)) || !is("tools/area.abandoned", offsetof(Base, abandoned)) ||
        !is("build/zone.stride", sizeof(Base)) || !is("build/zone.entity", offsetof(Base, entity))) return 0;

    // Both features classify the same resident ItemInfo, using the current build's typed fields.
    auto field = [types](const KilnType* t, const char* name, uint32_t size, uint8_t kind,
                         size_t* offset) -> const KilnType* {
        KilnTypeInfo info{};
        info.size = sizeof info;
        if (!t || types->type_info(t, &info) != KILN_OK || info.kind != KILN_TYPE_STRUCT) return nullptr;
        for (uint32_t i = 0; i < info.field_count; ++i) {
            KilnTypeField f{};
            if (types->type_field(t, i, &f) != KILN_OK || !f.name.ptr || !f.type || f.name.len != std::strlen(name) ||
                std::memcmp(f.name.ptr, name, f.name.len)) continue;
            KilnTypeInfo member{};
            member.size = sizeof member;
            if (types->type_info(f.type, &member) != KILN_OK || (size && member.type_size != size) || !member.type_size ||
                f.offset > info.type_size || member.type_size > info.type_size - f.offset) return nullptr;
            auto* resolved = f.type;
            // placedEntity has the TemplateReference alias on the known builds. Require the same storage size
            // at each step and the expected kind at the end.
            const uint32_t declared_size = member.type_size;
            for (int depth = 0; member.kind == KILN_TYPE_TYPEDEF && depth < 8; ++depth) {
                resolved = member.inner;
                if (!resolved || types->type_info(resolved, &member) != KILN_OK || member.type_size != declared_size)
                    return nullptr;
            }
            if (member.kind != kind) return nullptr;
            *offset = static_cast<size_t>(f.offset);
            return resolved;
        }
        return nullptr;
    };
    constexpr char kItemInfo[] = "keen::ItemInfo";
    const auto* item = types->type_by_name(KilnStr{kItemInfo, sizeof kItemInfo - 1});
    size_t equipment = 0;
    const auto* fields = field(item, "equipment", 0, KILN_TYPE_STRUCT, &equipment);
    if (!field(fields, "requiresAltarSlot", 1, KILN_TYPE_BOOL, &g_altar.altar_slot) ||
        !field(fields, "placedEntity", 16, KILN_TYPE_OBJECT_REFERENCE, &g_altar.placed_entity) ||
        !field(fields, "voxelObject", 16, KILN_TYPE_OBJECT_REFERENCE, &g_altar.voxel_object) ||
        !field(fields, "terrainVoxelObject", 16, KILN_TYPE_OBJECT_REFERENCE, &g_altar.terrain_object)) return 0;
    g_altar.altar_slot += equipment;
    g_altar.placed_entity += equipment;
    g_altar.voxel_object += equipment;
    g_altar.terrain_object += equipment;

    uint32_t hooks = 0;
    uintptr_t capture_site = 0, final_site = 0;
    int64_t helper_frame = 0, outer_locals = 0, bounds_end = 0;
    const auto& bits = kiln_rules_bits::g_cursor;
    const uint32_t needed = altar::waived(KILN_RULES_ALTAR_PLACEMENT_MASK, bits) |
                            bits.invalid | bits.disabled | bits.outside_zone;
    // The current feature covers 11 distinct waivable refusals, plus the three guard bits. A missing enum or alias
    // must disable the feature and preserve vanilla, especially when the invalid/disabled bits cannot be identified.
    if (stored && reported_hook && std::popcount(needed) == 14 && feature("rules.active_altar_placement") &&
        sym("rules/AltarPlacementCapture", &capture_site) && sym("rules/AltarPlacementFinal", &final_site) &&
        sym("rules/AltarCursorMainReturn", &g_altar.cursor_main_return) &&
        cst("rules/altar.zones", &g_altar.zones_offset) && g_altar.zones_offset > 0 &&
        cst("rules/altar.bounds", &g_altar.bounds_offset) && g_altar.bounds_offset > 0 &&
        cst("rules/altar.bounds_end", &bounds_end) && bounds_end - g_altar.bounds_offset == static_cast<int64_t>(offsetof(altar::Bounds, high)) &&
        cst("rules/altar.query_item", &g_altar.item_offset) && g_altar.item_offset > 0 &&
        cst("rules/altar.helper_frame", &helper_frame) && helper_frame < 0 && helper_frame >= -4096 &&
        cst("rules/altar.outer_locals", &outer_locals) && outer_locals > 0 && outer_locals < 4096) {
        g_altar.helper_return = -helper_frame;
        // Three saved registers and the return address, qualified by the CursorFlags prologue and epilogue.
        g_altar.caller_stack = outer_locals + 4 * sizeof(uintptr_t);
        if (h_altar_capture.install(api, owner, capture_site, &hk_altar_capture, "rules/AltarPlacementCapture") &&
            h_altar_final.install(api, owner, final_site, &hk_altar_final, "rules/AltarPlacementFinal")) {
            g_altar_placement.store(true, std::memory_order_release);
            hooks |= KILN_RULES_HOOK_ACTIVE_ALTAR_PLACEMENT;
        } else {
            h_altar_capture = {};
        }
    }
    uintptr_t removal_site = 0, item_find = 0;
    if (feature("rules.active_altar_removal") && sym("rules/AltarRemovalInhibitor", &removal_site) &&
        sym("items/ItemRegistryFind", &item_find) && cst("rules/altar.removal_zones", &g_altar.removal_zones_offset) &&
        g_altar.removal_zones_offset > 0 && cst("rules/altar.removal_registry", &g_altar.registry_offset) &&
        g_altar.registry_offset > 0 && cst("rules/altar.removal_item", &g_altar.target_item) && g_altar.target_item > 0 &&
        cst("rules/altar.removal_point", &g_altar.target_point) && g_altar.target_point > 0 &&
        cst("rules/altar.removal_handle", &g_altar.target_handle) && g_altar.target_handle > 0 &&
        cst("rules/altar.removal_kind", &g_altar.target_kind) && g_altar.target_kind > 0 &&
        cst("rules/altar.removal_result", &g_altar.removal_result) && g_altar.removal_result > 0) {
        g_find_item = reinterpret_cast<FindItem>(item_find);
        if (h_altar_removal.install(api, owner, removal_site, &hk_altar_removal, "rules/AltarRemovalInhibitor"))
            hooks |= KILN_RULES_HOOK_ACTIVE_ALTAR_REMOVAL;
    }
    return hooks;
}

uint64_t cleared() { return g_cleared.load(std::memory_order_relaxed); }
uint64_t faults() { return g_faults.load(std::memory_order_relaxed); }

}  // namespace kiln_rules_cursor
