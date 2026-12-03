// SPDX-License-Identifier: MIT
// gate: binder localUi (the game's own UI memory kiln.ui.values and its siblings read and draw into on this client:
// the client-owned kind localUi, schema/registry/localUi.json (mods' providers recorded with their owner, nothing of
// it reaches another player); DESIGN 8.1 G15)
// ui.gemforge.sources (0.2.0-dev.29.15, GitHub issue 61): chest gems a server offered to this player, in the game's own
// GEMS grid at the Shroud Forge (kiln_ui_values.h gemforge_sources). Static evidence, client 26430625
// (docs/re/gems-forge.md, "Chest gems in the GEMS grid"):
//  - the grid ui/GemForgeGrid (0xcaefc0) draws every 0x48-byte view of the array its second argument names (it reads the
//    header's data and count only) and stores a clicked row's first 8 bytes, its InventorySlotId {page entity, slot},
//    at state+0x10;
//  - the next frame ui/GemForgeMenu resolves that key only in the local model's main views; both paths meet at
//    ui/GemForgeSelectResolve (0xcacfa4) with the selected view at rbp-0x20 (item at rbp-0x18) and rdi = state;
//  - the action panel ui/GemForgeActions (0xd23f90) tests the price against the material summed over the player's
//    Generic views: ui/GemForgeAffordSlot (0xd243dc) and ui/GemForgeAffordUpgrade (0xd246cc), esi = have, r15d = cost,
//    r10d = material, r13 = state;
//  - the action's UI command carries the selected view's key, and the command processor writes it into
//    PlayerInput.weaponGemAction.weaponGem: the server's handler sees the chest's real slot.
// Since client 27054636 (also 27063612, 27093864; docs/re/gems-forge.md "Client 27054636"): the selected view sits at
// rbp-0x10 (sigdb ui/gemforge.selectedView, captured at the resolve's copy and at the action panel's lea r9), and each
// price test follows a call of stations/client.UiAvailableCount(ecx = material, the local model, the stock map): the
// bag plus, while the player stands in a base, the base's Magic-chest stock (as server 27054986 now pays the forge from
// them); the test reads eax, its return. sigdb names the same two sites there (the call's return), one strategy per
// shape; Kiln tells the shapes apart by the call in the exe file right before the site.
// Kiln appends the offered rows to the GEMS array (a copy; the game's array is untouched), fills the selected view for
// a key the model does not hold, and adds what the offer's payers hold to the price test. The hooks go in with the first
// rows a server sent (a client of a server that never offers stays vanilla) after each site's bytes were compared with
// the measured instructions (client 26430625) or proven against the exe file (the call shape: the call's target is
// UiAvailableCount and the live call and test are the file's); while no row is live every hook returns at once. The
// server decides everything.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "ui_values_internal.h"

namespace kiln::uivalues {
namespace {

constexpr char kSrcRow[] = "ui.gemforge.sources";
constexpr uint32_t kSrcMaxRows = 256, kSrcMaxPayers = 64, kSrcMaxArray = 4096;
constexpr int32_t kSrcGridPriority = -10;  // after ui.gemforge.inspect's link (priority 0): it captures the game's own list
using SrcGridFn = void (*)(void*, void*, void*, void*, float, uint8_t);
using SrcView = std::array<uint8_t, kViewBytes>;

struct SrcRow {
    KilnOwner owner = 0;
    KilnUiGemForgeSource s{};
};
struct SrcBook {
    std::mutex mu;
    std::vector<SrcRow> rows;
    std::vector<std::pair<KilnOwner, KilnUiGemForgePayer>> payers;
    uint64_t session = 0;     // the client world the rows were set in
    uint32_t player = 0;
    int state = 0;            // 0 not tried, 1 installed, -1 off
    char why[128] = "";
    std::vector<uint32_t> wanted;  // materials the price test asked about that no payer row covers (at most 8)
};
SrcBook& src_book() {
    static auto* s = new SrcBook;  // never destroyed: a game thread may run a hook while the process ends
    return *s;
}
std::atomic<bool> g_src_active{false};   // installed and not off
std::atomic<uint32_t> g_src_live{0};     // rows set (the hooks' first, lock-free test)
std::atomic<uint64_t> g_injected{0}, g_resolved{0}, g_priced{0};
std::atomic<uint32_t> g_src_unknown{0};  // rows dropped: an item the client's catalog does not know as a gem
SrcGridFn g_src_grid_next = nullptr;
thread_local std::vector<uint8_t> t_src_buf;
// Set before the hooks are published (g_src_active's release), read by them: the selected view's frame slot (rbp-
// relative) and its item's offset in it (sigdb ui/gemforge.selectedView, ui/view.item).
int64_t g_src_view = 0, g_src_view_item = 0;
// The call shape: the material the UiAvailableCount call before a price test was asked about (its mid hook), for the
// hook at that call's return on the same thread; taken once.
struct SrcCounted {
    bool set = false;
    uint32_t material = 0;
};
thread_local SrcCounted t_src_counted;

bool src_row_valid(const KilnUiGemForgeSource& r) {
    return r.size >= sizeof(KilnUiGemForgeSource) && r.page != 0 && r.slot <= 7 && r.item != 0 && r.pide != 0 &&
           r.reserved0 == 0 && r.reserved1 == 0 && r.reserved2 == 0;
}
// The client's own catalog knows the row's item as a loose gem (WeaponGem, 15): the only rows the GEMS grid lists. An
// item the catalog does not know (or no catalog) is never drawn.
bool src_row_known(const KilnUiGemForgeSource& r) {
    uint8_t cat = 0;
    return env().item_category && env().item_category(r.item, &cat) == 1 && cat == 15;
}
bool src_payer_valid(const KilnUiGemForgePayer& p) {
    return p.size >= sizeof(KilnUiGemForgePayer) && p.group != 0 && p.item != 0 && !p.reserved[0] && !p.reserved[1];
}

// The view the game would hold for the gem in that slot: key {page, slot}, item, count 1, item entity, level, rarity.
SrcView src_view_of(const KilnUiGemForgeSource& r) {
    SrcView v{};
    std::memcpy(v.data() + 0x00, &r.page, 4);
    v[0x04] = r.slot;
    std::memcpy(v.data() + 0x08, &r.item, 4);
    const uint32_t one = 1;
    std::memcpy(v.data() + 0x10, &one, 4);
    std::memcpy(v.data() + 0x14, &r.pide, 4);
    std::memcpy(v.data() + 0x24, &r.level, 4);
    v[0x2c] = r.rarity;
    return v;
}

// Lock held: the rows are of this client world and live; drops them otherwise. The live rows' count.
uint32_t src_prune_locked(SrcBook& s) {
    ClientNow now{};
    const bool here = env().client && env().client(&now) && now.local_player && now.session == s.session &&
                      now.local_player == s.player;
    const uint64_t ms = env().tick_ms ? env().tick_ms() : 0;
    for (auto it = s.rows.begin(); it != s.rows.end();)
        it = !here || it->s.expires_ms < ms || (env().owner_alive && !env().owner_alive(it->owner)) ? s.rows.erase(it) : std::next(it);
    if (s.rows.empty()) s.payers.clear();
    g_src_live.store(static_cast<uint32_t>(s.rows.size()), std::memory_order_release);
    return static_cast<uint32_t>(s.rows.size());
}

// The live row for a key; false when none. Takes the lock.
bool src_find_row(uint32_t page, uint8_t slot, KilnUiGemForgeSource* out) {
    SrcBook& s = src_book();
    std::lock_guard lk(s.mu);
    if (!src_prune_locked(s)) return false;
    for (const SrcRow& r : s.rows)
        if (r.s.page == page && r.s.slot == slot) {
            *out = r.s;
            return true;
        }
    return false;
}

// ---- the hooks ----
// The array the grid should draw: the game's (`header`), or a copy with the live chest rows appended in `mine`.
void* src_grid_array(void* header, uint64_t* mine) {
    std::vector<SrcView> extra;
    {
        SrcBook& s = src_book();
        std::lock_guard lk(s.mu);
        if (src_prune_locked(s))
            for (const SrcRow& r : s.rows) extra.push_back(src_view_of(r.s));
    }
    uint64_t data = 0, count = 0;
    const auto h = reinterpret_cast<uintptr_t>(header);
    if (extra.empty() || !env().read || !env().read(&data, h, 8) || !env().read(&count, h + 8, 8) || count > kSrcMaxArray ||
        (count && !data))
        return header;
    std::vector<uint8_t>& buf = t_src_buf;
    buf.assign(static_cast<size_t>(count + extra.size()) * kViewBytes, 0);
    if (count && !env().read(buf.data(), static_cast<uintptr_t>(data), static_cast<size_t>(count) * kViewBytes)) return header;
    uint64_t n = count;
    for (const SrcView& v : extra) {
        bool dup = false;  // the player's own list holds this key already: never twice
        for (uint64_t i = 0; i < count && !dup; ++i) dup = std::memcmp(buf.data() + i * kViewBytes, v.data(), 5) == 0;
        if (dup) continue;
        std::memcpy(buf.data() + n * kViewBytes, v.data(), kViewBytes);
        ++n;
    }
    if (n == count) return header;
    // a header of our own for the copy: data, count, capacity; no grow callback (the grid only reads data and count)
    mine[0] = reinterpret_cast<uint64_t>(buf.data());
    mine[1] = n;
    mine[2] = n;
    g_injected.fetch_add(1, std::memory_order_relaxed);
    return mine;
}

void hk_src_grid(void* state, void* header, void* rect, void* actions, float lower, uint8_t weapons) {
    if (weapons || !g_src_active.load(std::memory_order_acquire) || !g_src_live.load(std::memory_order_acquire))
        return g_src_grid_next(state, header, rect, actions, lower, weapons);
    alignas(16) uint64_t mine[8] = {};
    void* use = header;
    try {
        use = src_grid_array(header, mine);
    } catch (...) {  // an allocation failed: the game's own list, exactly once
        use = header;
    }
    g_src_grid_next(state, use, rect, actions, lower, weapons);
}

// The selected-row resolve: the key at state+0x10 found no view in the player's model (item 0 in the frame's selected
// view, rbp + g_src_view).
void KILN_CALL on_resolve(KilnRegisters* r, void*) {
    if (!r || !g_src_active.load(std::memory_order_acquire) || !g_src_live.load(std::memory_order_acquire)) return;
    uint64_t key = 0;
    uint32_t item = 0;
    const uintptr_t view = r->rbp + static_cast<uintptr_t>(g_src_view);
    if (!env().read(&key, r->rdi + 0x10, 8) || !env().read(&item, view + static_cast<uintptr_t>(g_src_view_item), 4) || item != 0) return;
    const auto page = static_cast<uint32_t>(key);
    const auto slot = static_cast<uint8_t>(key >> 32);
    KilnUiGemForgeSource row{};
    if (!page || !src_find_row(page, slot, &row)) return;
    const SrcView v = src_view_of(row);
    if (!env().write || !env().write(view, v.data(), v.size())) return;
    r->rcx = row.item;  // as the found path leaves it: the item the next call looks up
    g_resolved.fetch_add(1, std::memory_order_relaxed);
}

// One price test of the selected row (state = the action panel's r13, the selected key at +0x10): `game` is what the
// game counted of `material`. True with *have when an offer's payer group answers it. The game's count is the player's
// own pages on client 26430625 (`counted` false): a "player first" group adds it. Since client 27054636 (`counted`) it
// is UiAvailableCount's, the bag plus, in a base, the base's Magic chests, the very containers a "player first" group
// (PlayerThenBaseStorage) pays from after the player: that group shows the greater of the two, never both added.
bool src_price(uintptr_t state, uint32_t material, uint32_t game, bool counted, uint32_t* have) {
    uint64_t key = 0;
    if (!env().read(&key, state + 0x10, 8)) return false;
    KilnUiGemForgeSource row{};
    if (!src_find_row(static_cast<uint32_t>(key), static_cast<uint8_t>(key >> 32), &row) || !row.group) return false;
    SrcBook& s = src_book();
    std::lock_guard lk(s.mu);
    for (const auto& [owner, p] : s.payers)
        if (p.group == row.group && p.item == material) {
            uint64_t n = p.count;
            if (p.player_first) n = counted ? std::max<uint64_t>(game, p.count) : uint64_t{game} + p.count;
            *have = static_cast<uint32_t>(std::min<uint64_t>(n, 0x7fffffffu));
            g_priced.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
    if (s.wanted.size() < 8 && std::find(s.wanted.begin(), s.wanted.end(), material) == s.wanted.end()) s.wanted.push_back(material);
    return false;
}

// A price test of client 26430625: esi = what the player's pages hold of r10d, r15d the cost; r13 = state.
void KILN_CALL on_price(KilnRegisters* r, void*) {
    if (!r || !g_src_active.load(std::memory_order_acquire) || !g_src_live.load(std::memory_order_acquire)) return;
    uint32_t have = 0;
    if (src_price(r->r13, static_cast<uint32_t>(r->r10), static_cast<uint32_t>(r->rsi), false, &have)) r->rsi = have;
}

// The call shape, at the UiAvailableCount call before a price test: ecx = the material it counts (its first argument).
void KILN_CALL on_price_call(KilnRegisters* r, void*) {
    t_src_counted.set = false;
    if (!r || !g_src_active.load(std::memory_order_acquire) || !g_src_live.load(std::memory_order_acquire)) return;
    t_src_counted.material = static_cast<uint32_t>(r->rcx);
    t_src_counted.set = true;
}

// The call shape, at that call's return (the price test): eax = the game's count, r15d the cost; r13 = state.
void KILN_CALL on_price_counted(KilnRegisters* r, void*) {
    const SrcCounted c = t_src_counted;
    t_src_counted.set = false;  // one call's material answers its own return only
    if (!r || !c.set || !g_src_active.load(std::memory_order_acquire) || !g_src_live.load(std::memory_order_acquire)) return;
    uint32_t have = 0;
    if (src_price(r->r13, c.material, static_cast<uint32_t>(r->rax), true, &have)) r->rax = have;
}

// The measured instruction bytes at each site (client 26430625): a site that differs (another build, another detour)
// leaves the feature off. The price tests' entries apply to client 26430625's shape only; the call shape is proven
// against the exe file instead (src_calls_avail, src_counted_live).
struct SrcSite {
    const char* symbol;
    std::array<uint8_t, 12> bytes;
    size_t n;
};
const SrcSite kSrcSites[] = {
    {"ui/GemForgeSelectResolve", {0x48, 0x8B, 0x05}, 3},  // mov rax, [rip+UiApp] (the meeting point)
    {"ui/GemForgeAffordSlot", {0x41, 0x3B, 0xF7, 0x0F, 0x93, 0x44, 0x24, 0x51}, 8},                  // cmp esi,r15d; setae [rsp+0x51]
    {"ui/GemForgeAffordUpgrade", {0x45, 0x3B, 0x66, 0x08, 0x73, 0x09, 0x41, 0x3B, 0xF7, 0x72, 0x04}, 11},  // cmp r12d,[r14+8]; jae; cmp esi,r15d; jb
};
// The resolve loop's view copy right before the meeting point: movsd xmm0, [rdx+0x40]; movsd [rbp+disp8], xmm0, the
// view's last qword into the frame's selected view (the bytes the mid hook relies on). The disp8 that follows is the
// build's: the captured slot + 0x40 (rbp+0x20 on client 26430625, rbp+0x30 since 27054636), checked in
// src_install_locked.
constexpr uint8_t kSrcResolveTail[] = {0xF2, 0x0F, 0x10, 0x42, 0x40, 0xF2, 0x0F, 0x11, 0x45};

bool src_site_ok(uintptr_t at, const uint8_t* want, size_t n) {
    uint8_t got[16]{};
    return at && n <= sizeof got && env().read && env().read(got, at, n) && std::memcmp(got, want, n) == 0;
}

// The call shape (client 27054636 on): the exe file holds a call rel32 of `avail` (stations/client.UiAvailableCount)
// ending at the price test `at` (E8 and a 32-bit displacement from the next instruction, as gemforge_contract's call
// edges read it).
constexpr uint8_t kCallRel32 = 0xE8;  // kiln-game-value: not a game value: the x86 opcode of call rel32
constexpr size_t kCallLen = 5;        // kiln-game-value: not a game value: call rel32's length
bool src_calls_avail(uintptr_t at, uintptr_t avail) {
    uint8_t call[kCallLen]{};
    if (!at || at < kCallLen || !avail || !env().file_bytes || !env().file_bytes(at - kCallLen, call, sizeof call) ||
        call[0] != kCallRel32)
        return false;
    int32_t rel = 0;
    std::memcpy(&rel, call + 1, sizeof rel);
    return static_cast<uintptr_t>(static_cast<intptr_t>(at) + rel) == avail;
}
// ... and the live call and the test after it are the file's (no other module's detour or redirect there). The window
// covers the call and the instructions sigdb's pattern pins after it (both tests are under 12 bytes).
constexpr size_t kCountedWindow = kCallLen + 12;  // kiln-game-value: not a game value: a comparison window
bool src_counted_live(uintptr_t at) {
    uint8_t file[kCountedWindow]{}, live[kCountedWindow]{};
    return env().file_bytes && env().read && env().file_bytes(at - kCallLen, file, sizeof file) &&
           env().read(live, at - kCallLen, sizeof live) && std::memcmp(file, live, sizeof file) == 0;
}

void src_off_locked(SrcBook& s, const char* why) {
    s.state = -1;
    std::snprintf(s.why, sizeof s.why, "%s", why);
    g_src_active.store(false, std::memory_order_release);
    logf(KILN_LOG_ERROR, "ui.values: ui.gemforge.sources is off for this process: %s (the forge stays vanilla)", why);
    if (env().row_off) env().row_off(kSrcRow, why);
}

bool src_install_locked(SrcBook& s) {
    if (s.state) return s.state > 0;
    uintptr_t grid = 0, resolve = 0, slot = 0, upgrade = 0, menu = 0, actions = 0, avail = 0;
    if (!env().layout_supported || !env().layout_supported()) return src_off_locked(s, "the Gem Forge's layout is not measured for this client image"), false;
    if (!sig_symbol("ui/GemForgeGrid", &grid) || !sig_symbol("ui/GemForgeSelectResolve", &resolve) ||
        !sig_symbol("ui/GemForgeAffordSlot", &slot) || !sig_symbol("ui/GemForgeAffordUpgrade", &upgrade) ||
        !sig_symbol("ui/GemForgeMenu", &menu) || !sig_symbol("ui/GemForgeActions", &actions))
        return src_off_locked(s, "a Gem Forge site did not resolve"), false;
    if (resolve <= menu || resolve - menu >= 8192 || slot <= actions || slot - actions >= 2400 || upgrade <= actions ||
        upgrade - actions >= 2400)
        return src_off_locked(s, "a Gem Forge site is outside its function"), false;
    int64_t stride = 0, selected = 0, view = 0, view_item = 0;
    if (!sig_constant("ui/view.stride", &stride) || stride != static_cast<int64_t>(kViewBytes) ||
        !sig_constant("ui/gemforge.selected", &selected) || selected != 0x10 ||
        !sig_constant("ui/view.item", &view_item) || view_item < 0 || view_item + 4 > stride)
        return src_off_locked(s, "the Gem Forge's view or selection layout changed"), false;
    // the selected view's frame slot: sigdb captures the raw disp8 (it has no signed 8-bit capture), as
    // ui_entity_check.cpp's iterator block
    if (!sig_constant("ui/gemforge.selectedView", &view) || view < 0 || view > 0xff)
        return src_off_locked(s, "the Gem Forge's selected view slot was not captured on this build"), false;
    view = static_cast<int8_t>(static_cast<uint8_t>(view));
    // the price tests' shape: both right after a call of UiAvailableCount in the exe file (client 27054636 on), or
    // neither (client 26430625's measured instructions)
    const bool have_avail = sig_symbol("stations/client.UiAvailableCount", &avail);
    const bool slot_call = have_avail && src_calls_avail(slot, avail), upgrade_call = have_avail && src_calls_avail(upgrade, avail);
    if (slot_call != upgrade_call)
        return src_off_locked(s, "the Gem Forge's two price tests are not of one shape (one follows a count call)"), false;
    const bool counted = slot_call;
    const uintptr_t at[] = {resolve, slot, upgrade};
    for (size_t i = 0; i < (counted ? 1 : std::size(kSrcSites)); ++i)
        if (!src_site_ok(at[i], kSrcSites[i].bytes.data(), kSrcSites[i].n))
            return src_off_locked(s, "a Gem Forge site's bytes are not the measured instructions (another build or another hook)"), false;
    if (counted && (!src_counted_live(slot) || !src_counted_live(upgrade)))
        return src_off_locked(s, "a Gem Forge price test's count call or test is not the exe file's (another hook or a redirect)"), false;
    // the copy's last movsd stores the view's last qword (its source displacement, the tail's byte after 42) at the
    // captured slot plus that displacement
    const uint8_t last = static_cast<uint8_t>(view + kSrcResolveTail[4]);
    if (!src_site_ok(resolve - sizeof kSrcResolveTail - 1, kSrcResolveTail, sizeof kSrcResolveTail) ||
        !src_site_ok(resolve - 1, &last, 1))
        return src_off_locked(s, "the selected-row resolve before the hook is not the measured copy"), false;
    g_src_view = view;
    g_src_view_item = view_item;
    // The grid's entry: untouched by anyone (sigdb's fingerprint, file bytes), or already Kiln's own (the GEMS snapshot).
    if (!gemforge_grid_hooked() && (!env().gemforge_abi || !env().gemforge_abi()))
        return src_off_locked(s, "the GEMS grid's entry is not the measured function (another build or another hook)"), false;
    if (!env().hook_raw || !env().hook_mid) return src_off_locked(s, "kiln.hooks is not here"), false;
    KilnResult rc = env().hook_raw(grid, "ui.values/GemForgeSources", kSrcGridPriority, reinterpret_cast<void*>(&hk_src_grid),
                                   reinterpret_cast<void**>(&g_src_grid_next));
    if (rc == KILN_OK && !g_src_grid_next) rc = KILN_ERR_INTERNAL;
    if (rc == KILN_OK) rc = env().hook_mid(resolve, "ui.values/GemForgeSelectResolve", &on_resolve);
    if (!counted) {
        if (rc == KILN_OK) rc = env().hook_mid(slot, "ui.values/GemForgeAffordSlot", &on_price);
        if (rc == KILN_OK) rc = env().hook_mid(upgrade, "ui.values/GemForgeAffordUpgrade", &on_price);
    } else {
        if (rc == KILN_OK) rc = env().hook_mid(slot - kCallLen, "ui.values/GemForgeAffordSlotCount", &on_price_call);
        if (rc == KILN_OK) rc = env().hook_mid(slot, "ui.values/GemForgeAffordSlot", &on_price_counted);
        if (rc == KILN_OK) rc = env().hook_mid(upgrade - kCallLen, "ui.values/GemForgeAffordUpgradeCount", &on_price_call);
        if (rc == KILN_OK) rc = env().hook_mid(upgrade, "ui.values/GemForgeAffordUpgrade", &on_price_counted);
    }
    if (rc != KILN_OK) return src_off_locked(s, "kiln.hooks refused a Gem Forge hook"), false;  // what went in stays inert
    s.state = 1;
    g_src_active.store(true, std::memory_order_release);
    logf(KILN_LOG_INFO, "ui.values: ui.gemforge.sources hooks installed (GEMS grid, selected-row resolve, two price tests%s): "
         "a server offered chest gems", counted ? " at their UiAvailableCount calls" : "");
    return true;
}

}  // namespace

KilnResult sources_set(KilnOwner owner, const KilnUiGemForgeSource* rows, uint32_t count, const KilnUiGemForgePayer* payers,
                       uint32_t payer_count) {
    if (!env().client_side || !env().client_side()) return KILN_ERR_UNAVAILABLE;
    if (!owner || count > kSrcMaxRows || payer_count > kSrcMaxPayers || (count && !rows) || (payer_count && !payers))
        return KILN_ERR_INVALID_ARGUMENT;
    for (uint32_t i = 0; i < count; ++i)
        if (!src_row_valid(rows[i])) return KILN_ERR_INVALID_ARGUMENT;
    for (uint32_t i = 0; i < payer_count; ++i)
        if (!src_payer_valid(payers[i])) return KILN_ERR_INVALID_ARGUMENT;
    if (!env().owner_alive || !env().owner_alive(owner)) return KILN_ERR_REVOKED;
    SrcBook& s = src_book();
    std::lock_guard lk(s.mu);
    auto drop = [&] {
        s.rows.erase(std::remove_if(s.rows.begin(), s.rows.end(), [&](const SrcRow& r) { return r.owner == owner; }), s.rows.end());
        s.payers.erase(std::remove_if(s.payers.begin(), s.payers.end(), [&](const auto& p) { return p.first == owner; }), s.payers.end());
    };
    if (!count) {  // a removal never needs the feature
        drop();
        src_prune_locked(s);
        return KILN_OK;
    }
    if (!env().row_available || !env().row_available(kSrcRow)) return KILN_ERR_UNAVAILABLE;
    if (!src_install_locked(s)) return KILN_ERR_UNAVAILABLE;
    ClientNow now{};
    if (!env().client || !env().client(&now) || !now.local_player) return KILN_ERR_UNAVAILABLE;  // no client world now
    if (now.session != s.session || now.local_player != s.player) {
        s.rows.clear();
        s.payers.clear();
        s.wanted.clear();
        s.session = now.session;
        s.player = now.local_player;
    }
    drop();
    uint32_t unknown = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!src_row_known(rows[i])) {
            ++unknown;
            continue;
        }
        SrcRow r;
        r.owner = owner;
        r.s = rows[i];
        r.s.size = sizeof r.s;
        s.rows.push_back(r);
    }
    for (uint32_t i = 0; i < payer_count; ++i) {
        KilnUiGemForgePayer p = payers[i];
        p.size = sizeof p;
        s.payers.push_back({owner, p});
        s.wanted.erase(std::remove(s.wanted.begin(), s.wanted.end(), p.item), s.wanted.end());
    }
    if (unknown && g_src_unknown.fetch_add(unknown) == 0)
        logf(KILN_LOG_WARN, "ui.values: %u offered chest gem row(s) dropped: the item is not a gem in this client's catalog", unknown);
    src_prune_locked(s);
    return KILN_OK;
}

KilnResult sources_state(KilnUiGemForgeSourcesState* out) {
    if (!out || out->size < sizeof(KilnUiGemForgeSourcesState)) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    std::memset(out, 0, sizeof *out);
    out->size = size;
    SrcBook& s = src_book();
    std::lock_guard lk(s.mu);
    out->installed = s.state > 0;
    out->off = s.state < 0;
    out->rows = src_prune_locked(s);
    out->wanted_count = static_cast<uint32_t>(std::min<size_t>(s.wanted.size(), 8));
    for (uint32_t i = 0; i < out->wanted_count; ++i) out->wanted[i] = s.wanted[i];
    out->injected = g_injected.load();
    out->resolved = g_resolved.load();
    out->priced = g_priced.load();
    std::snprintf(out->why, sizeof out->why, "%s", s.why);
    return KILN_OK;
}

void sources_owner_retired(KilnOwner owner) {
    SrcBook& s = src_book();
    std::lock_guard lk(s.mu);
    s.rows.erase(std::remove_if(s.rows.begin(), s.rows.end(), [&](const SrcRow& r) { return r.owner == owner; }), s.rows.end());
    s.payers.erase(std::remove_if(s.payers.begin(), s.payers.end(), [&](const auto& p) { return p.first == owner; }), s.payers.end());
    src_prune_locked(s);
}

void sources_reset_for_tests() {
    SrcBook& s = src_book();
    std::lock_guard lk(s.mu);
    s.rows.clear();
    s.payers.clear();
    s.wanted.clear();
    s.session = 0;
    s.player = 0;
    s.state = 0;
    s.why[0] = 0;
    g_src_active = false;
    g_src_live = 0;
    g_injected = g_resolved = g_priced = 0;
    g_src_unknown = 0;
    g_src_grid_next = nullptr;
    g_src_view = g_src_view_item = 0;
    t_src_counted = {};
}

}  // namespace kiln::uivalues
