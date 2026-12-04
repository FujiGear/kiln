// SPDX-License-Identifier: MIT
// kiln.ui.entityscreens v3 (ui_native_entity_nav.cpp, 0.2.0-dev.32.16, kiln#181) on the entity screens' fakes
// (ui_native_entity_screens_test.inc): the screen's header is a fake that, each UI frame its screen draws, calls the
// bar's provider (Kiln's raw hook in front of the game's) with the header's list (64-byte entries, count at +8, room
// for 10 inline at +0x10, no allocator: a push past the room is the game's fatal stop, never a grow; the fake records it
// and every test requires it never happened), draws each entry it finds, reads the returned selection, applies the
// frame's navigation (Q/E, LB/RB: one step; the mouse: an entry) clamped to the list, and writes it back. The game's
// provider pushes the game's own entries (an NPC's: its name | Item Upgrades | Manual Crafting | Backpack | Skills; a
// station's: the last four) with its look and returns the screen's own tab selection. Covers: availability and its
// refusals (server, unmeasured build, unresolved names and values, a value that is not Kiln's, the row, the open path,
// kiln.ui's tick, a refused link), arguments, one session at a time, SHOWN / SELECTED / ENDED (closed, by the mod, world
// change, not shown, unavailable, failed), the mod's labels drawn with the game's look and the game's entries, input
// and selection not there, the screen's own selection back on its crafting menu, nav_set, a switch to another NPC and
// to a station without losing the session, a close while a switch waits to be asked (kiln#181 reopened: the back,
// Escape, the game's close, another interaction, a world change, two switches, other requests, a racing switch), a
// revoked owner, faults of the push and the writes, the list's room.
namespace navtest {

using estest::get32;
using estest::kInGame;
using estest::kNpc;
using estest::kStation;
using estest::NPC;
using estest::play_mem;
using estest::put32;
using estest::STATION;

constexpr const char* kNavRow = "ui.entity_screens.nav";
constexpr const char* kTabsLabel = "ui.entity_screens/NavTabs";
constexpr uint32_t kEntry = 64;
constexpr uint32_t kSelectedAt = 0x30, kTextAt = 0x18, kMarkAt = 0x38;
constexpr uint32_t kSurvivor2 = 501;

struct FakeList {  // the header's list
    uint8_t* data;
    uint64_t count;
    uint64_t cap;
    void* grow;
    void* allocator;  // none (the header's): the list cannot grow
};
static_assert(offsetof(FakeList, count) == 8 && offsetof(FakeList, cap) == 16);
alignas(16) uint8_t tabs_code[16];  // the provider's stand-in (the hook target)
alignas(16) uint8_t room[10 * kEntry];
FakeList list;
uint64_t list_room = 10;  // the room the header gives its list (10: every measured build)
int past_room = 0;        // pushes past the list's room: the game's fatal error ("No allocator set in BaseDynamicArray")
bool push_faults = false;
int push_fault_at = -1;  // the push call (from 0, counted by `pushes`) that faults
int pushes = 0;
bool ui_data = true;  // the provider finds the UI's data (else it returns 0 and the header draws no bar)
uint64_t game_sel = 0;  // the screen's own tab selection in the UI's data
bool qualify_values = true;  // the fake qualification compares the bar's values (off: ensure's own checks are tested)
const char* const kGameLabels[] = {"Balthazar", "Item Upgrades", "Manual Crafting", "Backpack", "Skills"};
text::GameText game_labels[5];

uint64_t fake_push(uintptr_t l, const void* entry) {
    auto* L = reinterpret_cast<FakeList*>(l);
    if (L->count >= L->cap) {  // the grow callback without an allocator: the game stops there (the fake counts it)
        ++past_room;
        return 0;
    }
    uint8_t* at = L->data + L->count * kEntry;
    std::memcpy(at, entry, kEntry);
    ++L->count;
    return reinterpret_cast<uint64_t>(at);
}

// The game's provider: an NPC's five entries or a station's four, with the game's look, and the screen's selection.
uintptr_t game_tabs(uint8_t hud, uintptr_t l) {
    if (!ui_data) return 0;
    const size_t n = hud == kNpc ? 5 : hud == kStation ? 4 : 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t k = hud == kNpc ? i : i + 1;
        uint8_t e[kEntry] = {};
        e[1] = 0x8c;  // the header's style
        put32(e, 4, static_cast<uint32_t>(0x100 + k));
        std::memcpy(e + kTextAt, &game_labels[k], sizeof game_labels[k]);
        e[kSelectedAt] = game_sel == i ? 1 : 0;
        e[0x32] = 1;
        const float alpha = 1.0f;
        std::memcpy(e + 0x34, &alpha, 4);
        e[kMarkAt] = k == 1 ? 1 : 0;  // Item Upgrades' badge
        e[kMarkAt + 2] = k == 3 ? 1 : 0;
        fake_push(l, e);
    }
    return addr(&game_sel);
}

struct Bar {
    bool drawn = false;
    std::vector<std::string> labels;
    std::vector<uint64_t> fnv;
    std::vector<uint8_t> selected, hidden, marks;
    uint8_t style = 0;
    uint32_t frame_part = 0;
    float alpha = 0;
    uintptr_t sel_ptr = 0;
    uint64_t sel = 0;
};
Bar bar;
int input = 0;   // this frame's Q/E or LB/RB: -1, +1
int click = -1;  // this frame's mouse pick

uintptr_t call_tabs(uint8_t hud, uintptr_t l) {
    for (const auto& r : fake::raws)
        if (r.target == addr(tabs_code) && r.label == kTabsLabel)
            return reinterpret_cast<uintptr_t (*)(uint8_t, uintptr_t)>(r.fn)(hud, l);
    return game_tabs(hud, l);
}
bool hooked() {
    size_t n = 0;
    for (const auto& r : fake::raws) n += r.target == addr(tabs_code) && r.label == kTabsLabel && r.priority == 0;
    return n == 1;
}

// The screen's header in a UI frame: the bar from the provider, drawn, the frame's navigation on its selection.
void header(uint8_t hud) {
    std::memset(room, 0xEE, sizeof room);
    list = FakeList{room, 0, list_room, reinterpret_cast<void*>(&fake_push), nullptr};
    bar = Bar{};
    const uintptr_t sel = call_tabs(hud, addr(&list));
    if (!sel) {  // no UI data: the list is freed, no bar
        input = 0;
        click = -1;
        return;
    }
    bar.drawn = true;
    bar.sel_ptr = sel;
    for (uint64_t i = 0; i < list.count; ++i) {
        const uint8_t* e = list.data + i * kEntry;
        text::GameText t{};
        std::memcpy(&t, e + kTextAt, sizeof t);
        bar.labels.emplace_back(t.p, t.n);
        bar.fnv.push_back(t.fnv);
        bar.selected.push_back(e[kSelectedAt]);
        bar.hidden.push_back(e[0]);
        bar.marks.push_back(e[kMarkAt] | e[kMarkAt + 1] | e[kMarkAt + 2]);
        if (i == 0) {
            bar.style = e[1];
            bar.frame_part = get32(e, 4);
            std::memcpy(&bar.alpha, e + 0x34, 4);
        }
    }
    uint64_t v = 0;
    std::memcpy(&v, reinterpret_cast<const void*>(sel), 8);
    if (click >= 0)
        v = static_cast<uint64_t>(click);
    else if (input < 0 && v > 0)
        --v;
    else if (input > 0)
        ++v;
    if (list.count && v >= list.count) v = list.count - 1;
    std::memcpy(reinterpret_cast<void*>(sel), &v, 8);
    bar.sel = v;
    input = 0;
    click = -1;
}

// A UI frame: the crafting screen's header when its screen draws, then the entity screens' frame (its UI tick last).
void frame() {
    const uint8_t hud = play_mem[estest::kHudAt];
    if ((hud == kNpc || hud == kStation) && get32(play_mem, estest::kTargetAt))
        header(hud);
    else
        bar = Bar{};
    estest::ui_frame();
}
void step() {
    estest::update();
    frame();
}

struct NavGot {
    KilnUiEntityNavEvent e;
    std::string reason;
    void* user;
};
std::vector<NavGot> events;
std::function<void(const KilnUiEntityNavEvent*)> on_event_once;
void KILN_CALL on_event(const KilnUiEntityNavEvent* e, void* user) {
    events.push_back({*e, e->reason, user});
    if (on_event_once) {
        auto f = std::move(on_event_once);
        on_event_once = nullptr;
        f(e);
    }
}
void KILN_CALL throwing_event(const KilnUiEntityNavEvent* e, void* user) {
    on_event(e, user);
    throw std::runtime_error("a mod's navigation event bug");
}
size_t count_of(uint32_t kind) {
    size_t n = 0;
    for (const auto& g : events) n += g.e.kind == kind;
    return n;
}
const NavGot* last() { return events.empty() ? nullptr : &events.back(); }
// exactly one ENDED, the last event, with `why`
bool ended_with(uint32_t why) {
    return count_of(KILN_UI_ENTITY_NAV_ENDED) == 1 && last()->e.kind == KILN_UI_ENTITY_NAV_ENDED && last()->e.why == why &&
           last()->e.size == sizeof(KilnUiEntityNavEvent) && !last()->reason.empty();
}

std::vector<std::pair<void (*)(uint64_t, void*), void*>> subs;  // kiln.ui's UI tick: every subscriber
void dispatch(uint64_t f, void*) {
    const auto now = subs;
    for (const auto& [fn, user] : now) fn(f, user);
}

bool qualified(const char* f, std::string* why) {
    if (std::string(f) != kNavRow) return estest::fake_qualified(f, why);
    if (estest::image_sha != estest::kMeasured && estest::image_sha != estest::kMeasuredNew)
        return *why = "ui.entity_screens.nav is measured on game builds 26430625, 27054636, 27063612, 27093864 only; "
                      "this game is another build",
               false;
    if (!qualify_values) return true;
    const std::map<std::string, int64_t> want = {
        {"ui/entity_nav.npc", 27},      {"ui/entity_nav.station", 25},  {"ui/entity_nav.count", 8},
        {"ui/entity_nav.shift", 6},     {"ui/entity_nav.selected", 48}, {"ui/entity_nav.text", 24},
        {"ui/entity_nav.text_hash", 40}, {"ui/entity_nav.mark_a", 56},  {"ui/entity_nav.mark_b", 57},
        {"ui/entity_nav.mark_c", 58},   {"ui/entity_nav.capacity", 16}};
    for (const auto& [n, v] : want) {
        const auto it = fake::constants.find(n);
        if (it == fake::constants.end()) return *why = n + " did not resolve", false;
        if (it->second != v) return *why = n + " is not the value measured on this build", false;
    }
    return true;
}

KilnResult (*hook_raw_before)(uintptr_t, const char*, int32_t, void*, void**) = nullptr;
bool (*qualified_before)(const char*, std::string*) = nullptr;

void setup() {
    estest::setup();
    entity_nav_reset_for_tests();
    std::memset(tabs_code, 0xCC, sizeof tabs_code);
    for (size_t i = 0; i < 5; ++i)
        game_labels[i] = {kGameLabels[i], std::strlen(kGameLabels[i]), text::fnv64(kGameLabels[i], std::strlen(kGameLabels[i]))};
    list_room = 10;  // past_room is never reset: the last check covers every test
    push_faults = false;
    push_fault_at = -1;
    pushes = 0;
    ui_data = true;
    game_sel = 0;
    qualify_values = true;
    input = 0;
    click = -1;
    bar = Bar{};
    events.clear();
    on_event_once = nullptr;
    subs.clear();
    fake::symbols["ui/EntityNavTabs"] = addr(tabs_code);
    fake::symbols["ui/EntityNavPush"] = reinterpret_cast<uintptr_t>(&fake_push);
    const std::map<std::string, int64_t> values = {
        {"ui/entity_nav.npc", 27},      {"ui/entity_nav.station", 25},  {"ui/entity_nav.count", 8},
        {"ui/entity_nav.shift", 6},     {"ui/entity_nav.selected", 48}, {"ui/entity_nav.text", 24},
        {"ui/entity_nav.text_hash", 40}, {"ui/entity_nav.mark_a", 56},  {"ui/entity_nav.mark_b", 57},
        {"ui/entity_nav.mark_c", 58},   {"ui/entity_nav.capacity", 16}};
    for (const auto& [n, v] : values) fake::constants[n] = v;
    fake::rows.insert(kNavRow);
    estest::open.insert(kNavRow);
    estest::world[kSurvivor2] = 0x4da88f74;  // another survivor with its own workshop
    Env& e = env();
    e.client_world = []() -> uintptr_t { return 1; };
    e.component = [](uintptr_t w, uint32_t, uint32_t target) -> uintptr_t {
        const auto it = estest::world.find(target);
        return w && it != estest::world.end() && it->second ? addr(&it->second) : 0;
    };
    if (!hook_raw_before) hook_raw_before = e.hook_raw;
    if (!qualified_before) qualified_before = e.qualified;
    e.qualified = &qualified;
    e.subscribe_ui_tick = [](void (*fn)(uint64_t, void*), void* user) {
        ++estest::tick_subscriptions;
        if (!estest::ticks_ok) return false;
        subs.push_back({fn, user});
        estest::tick_fn = &dispatch;
        estest::tick_user = nullptr;
        return true;
    };
    e.hook_raw = [](uintptr_t t, const char* label, int32_t priority, void* fn, void** original) -> KilnResult {
        if (fake::hook_result != KILN_OK) return fake::hook_result;
        if (!estest::refuse_label.empty() && estest::refuse_label == label) return KILN_ERR_UNAVAILABLE;
        fake::raws.push_back({t, label, fn, original, priority});
        *original = reinterpret_cast<void*>(&game_tabs);  // kiln.hooks sets the continuation before it links
        return KILN_OK;
    };
    e.call_entity_nav_push = [](uintptr_t fn, uintptr_t l, const void* entry, uint64_t* rax) {
        const int at = pushes++;
        if (push_faults || at == push_fault_at) return false;
        *rax = reinterpret_cast<uint64_t (*)(uintptr_t, const void*)>(fn)(l, entry);
        return true;
    };
    e.call_entity_nav_event = [](KilnUiEntityNavEventFn fn, const KilnUiEntityNavEvent* ev, void* user) {
        try {
            fn(ev, user);
            return true;
        } catch (...) {
            return false;
        }
    };
}

const KilnUiEntityScreensApi* T() { return entity_screens_table(); }
KilnUiEntityNavStatus status_now() {
    KilnUiEntityNavStatus s{};
    s.size = sizeof s;
    T()->nav_status(&s);
    return s;
}
bool rows_off_has(const char* row) {
    return std::find(fake::rows_off.begin(), fake::rows_off.end(), row) != fake::rows_off.end();
}

struct Nav {
    std::vector<std::string> names;
    std::vector<const char*> ptrs;
    KilnUiEntityNav nav{};
    Nav(const Nav&) = delete;
    Nav& operator=(const Nav&) = delete;
    Nav(size_t n, uint32_t selected = 0, const char* prefix = "Survivor ") {
        for (size_t i = 0; i < n; ++i) names.push_back(prefix + std::to_string(i + 1));
        for (const auto& s : names) ptrs.push_back(s.c_str());
        nav.size = sizeof nav;
        nav.count = static_cast<uint32_t>(n);
        nav.selected = selected;
        nav.labels = ptrs.data();
    }
};
KilnResult begin_rc(KilnOwner o, uint32_t target, uint32_t screen, const KilnUiEntityNav* nav, uint64_t* session,
                    void* user = nullptr, KilnUiEntityNavEventFn fn = &on_event) {
    return T()->nav_begin(o, target, screen, nav, fn, user, session);
}
uint64_t begin(KilnOwner o, uint32_t target, uint32_t screen, const Nav& n, void* user = nullptr,
               KilnUiEntityNavEventFn fn = &on_event) {
    uint64_t s = 0;
    return begin_rc(o, target, screen, &n.nav, &s, user, fn) == KILN_OK ? s : 0;
}
uint64_t open(KilnOwner o, uint64_t session, uint32_t target, uint32_t screen) {
    uint64_t id = 0;
    return T()->nav_switch(o, session, target, screen, &estest::on_done, nullptr, &id) == KILN_OK ? id : 0;
}
// First use schedules; the post-frame UI tick puts the links in.
bool prepared() {
    const bool available = status_now().available == 1;
    estest::tick();
    return available && entnav::g_on.load() && entscreens::g_on.load() && hooked();
}
// A session over `screen` about `target`, opened through it and shown (its SHOWN delivered).
uint64_t show(KilnOwner o, uint32_t target, uint32_t screen, const Nav& n, void* user = nullptr,
              KilnUiEntityNavEventFn fn = &on_event) {
    const uint64_t s = begin(o, target, screen, n, user, fn);
    if (!s || !open(o, s, target, screen)) return 0;
    for (int i = 0; i < 8 && !count_of(KILN_UI_ENTITY_NAV_SHOWN); ++i) step();
    for (int i = 0; i < 6; ++i) step();  // the open request answered
    return count_of(KILN_UI_ENTITY_NAV_SHOWN) == 1 ? s : 0;
}
bool game_bar(uint8_t hud = kNpc) {
    const size_t n = hud == kNpc ? 5 : 4;
    if (!bar.drawn || bar.labels.size() != n || bar.sel_ptr != addr(&game_sel)) return false;
    for (size_t i = 0; i < n; ++i)
        if (bar.labels[i] != kGameLabels[hud == kNpc ? i : i + 1]) return false;
    return true;
}
bool kiln_bar(const Nav& n, uint32_t selected) {
    if (!bar.drawn || bar.labels.size() != n.names.size() || bar.sel_ptr != addr(&entnav::g_sel)) return false;
    for (size_t i = 0; i < n.names.size(); ++i)
        if (bar.labels[i] != n.names[i] || bar.fnv[i] != text::fnv64(n.names[i].data(), n.names[i].size()) ||
            bar.hidden[i] != 0 || bar.marks[i] != 0 || bar.selected[i] != (i == selected ? 1 : 0))
            return false;
    return bar.sel == selected;
}

// ---------------------------------------------------------------------------------------------------------------------

void nav_table_and_install() {
    setup();
    CHECK(T()->header.size == sizeof(KilnUiEntityScreensApi) && sizeof(KilnUiEntityScreensApi) == 88 &&
              T()->header.version >= 3 && T()->nav_status && T()->nav_begin && T()->nav_set && T()->nav_switch &&
              T()->nav_end,
          "entity nav: the entity screens' table v3 (v4 since 0.2.0-dev.32.17, its size unchanged) {%u, %u} ends with nav_status, nav_begin, nav_set, nav_switch, nav_end",
          T()->header.size, T()->header.version);
    CHECK(fake::raws.empty() && fake::mids.empty() && estest::tick_subscriptions == 0,
          "entity nav: nothing is hooked or subscribed before the first call");
    CHECK(T()->nav_status(nullptr) == KILN_ERR_INVALID_ARGUMENT, "entity nav: status without a record -> INVALID_ARGUMENT");
    KilnUiEntityNavStatus small{};
    small.size = sizeof small - 1;
    CHECK(T()->nav_status(&small) == KILN_ERR_INVALID_ARGUMENT && fake::raws.empty(),
          "entity nav: a status record too small -> INVALID_ARGUMENT, nothing scheduled");
    KilnUiEntityNavStatus s{};
    std::memset(s.reason, 'x', sizeof s.reason);
    s.size = sizeof s;
    CHECK(T()->nav_status(&s) == KILN_OK && s.available == 1 && s.reason[0] == 0 && s.open == 0 &&
              s.screens == ((1u << NPC) | (1u << STATION)),
          "entity nav: on a measured build with every name and value: available over both crafting screens, no reason "
          "(%u %#x '%.60s')",
          s.available, s.screens, s.reason);
    CHECK(fake::raws.empty() && fake::mids.empty() && estest::tick_subscriptions == 2,
          "entity nav: the first status schedules (the open path's tick and its own) without patching on the caller's "
          "thread (%zu raws, %zu mids, %d ticks)",
          fake::raws.size(), fake::mids.size(), estest::tick_subscriptions);
    header(kNpc);
    CHECK(game_bar(), "entity nav: before the link the header draws the game's own bar");
    estest::tick();
    CHECK(hooked() && fake::raws.size() == 1 && estest::installed() && entnav::g_on.load(),
          "entity nav: the UI tick links the bar's provider once (raw, label %s) next to the open path's hooks", kTabsLabel);
    status_now();
    estest::tick();
    CHECK(fake::raws.size() == 1 && estest::tick_subscriptions == 2, "entity nav: later calls link nothing again");
    header(kNpc);
    CHECK(game_bar() && game_sel == 0, "entity nav: linked, no session: the game's own bar and selection as they are");
    game_sel = 3;
    header(kStation);
    CHECK(game_bar(kStation) && bar.sel == 3 && bar.selected[3] == 1,
          "entity nav: no session: a station's bar is the game's with the game's selection");
    CHECK(fake::logged("links the game's navigation bar") == 1, "entity nav: kiln.log says the link is in, once");
}

struct Refusal {
    const char* name;
    std::function<void()> make;
    const char* reason;
    bool row_off;
    bool for_good;
};
void nav_unavailable() {
    const Refusal cases[] = {
        {"a dedicated server", [] { fake::client_side = false; }, "dedicated server", false, true},
        {"an unmeasured build", [] { estest::image_sha = std::string(64, '0'); }, "not measured on this game build", true,
         true},
        {"the row held", [] { fake::rows.erase(kNavRow); }, "kiln.caps shows ui.entity_screens.nav unavailable", false,
         false},
        {"the feature unresolved", [] { estest::open.erase(kNavRow); }, "ui.entity_screens.nav did not resolve", true,
         true},
        {"the open path unavailable", [] { estest::open.erase(estest::kRow); }, "screens about an entity are", false,
         false},
        {"no component reader", [] { env().component = nullptr; }, "crafting component lookup", true, true},
        {"no client world reader", [] { env().client_world = nullptr; }, "crafting component lookup", true, true},
        {"the push unresolved", [] { fake::symbols.erase("ui/EntityNavPush"); }, "push did not resolve", true, true},
        {"the provider unresolved", [] { fake::symbols.erase("ui/EntityNavTabs"); }, "push did not resolve", true, true},
        {"a value unresolved",
         [] {
             qualify_values = false;
             fake::constants.erase("ui/entity_nav.mark_c");
         },
         "ui/entity_nav.mark_c did not resolve", true, true},
        {"the NPC screen not Kiln's",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.npc"] = 26;
         },
         "does not agree", true, true},
        {"the station screen not Kiln's",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.station"] = 27;
         },
         "does not agree", true, true},
        {"an entry larger than Kiln's room",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.shift"] = 9;
         },
         "does not agree", true, true},
        {"a field outside the entry",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.selected"] = 64;
         },
         "does not agree", true, true},
        {"the hidden byte as a field",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.mark_a"] = 0;
         },
         "does not agree", true, true},
        {"the hash not after the view",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.text_hash"] = 32;
         },
         "does not agree", true, true},
        {"a value not measured", [] { fake::constants["ui/entity_nav.count"] = 0x10; }, "not the value measured", true,
         true},
        {"the capacity unresolved",
         [] {
             qualify_values = false;
             fake::constants.erase("ui/entity_nav.capacity");
         },
         "ui/entity_nav.capacity did not resolve", true, true},
        {"the capacity as the count",
         [] {
             qualify_values = false;
             fake::constants["ui/entity_nav.capacity"] = 8;
         },
         "does not agree", true, true},
        {"no UI tick", [] { estest::ticks_ok = false; }, "UI tick", false, false},
    };
    for (const auto& c : cases) {
        setup();
        c.make();
        const KilnUiEntityNavStatus s = status_now();
        const KilnOwner o = fake::owner("mod:refused");
        const Nav n(3);
        uint64_t session = 7;
        const KilnResult rc = begin_rc(o, 500, NPC, &n.nav, &session);
        estest::tick();
        header(kNpc);
        CHECK(s.available == 0 && s.screens == 0 && std::strstr(s.reason, c.reason) && rc == KILN_ERR_UNAVAILABLE &&
                  session == 0 && !hooked() && game_bar() && rows_off_has(kNavRow) == c.row_off &&
                  (entnav::g->ready < 0) == c.for_good,
              "entity nav unavailable (%s): status says why ('%.90s'), begin -> UNAVAILABLE, nothing linked, the game's "
              "bar; row reported off: %d; for the session: %d",
              c.name, s.reason, c.row_off, c.for_good);
    }
    // not yet is no verdict: the row comes back, kiln.ui's tick comes
    setup();
    fake::rows.erase(kNavRow);
    status_now();
    fake::rows.insert(kNavRow);
    CHECK(status_now().available == 1, "entity nav unavailable: a held row is no verdict (available once it is not held)");
    setup();
    estest::ticks_ok = false;
    status_now();
    estest::ticks_ok = true;
    CHECK(prepared(), "entity nav unavailable: no UI tick yet is no verdict (linked once kiln.ui has its tick)");
    // the boot: an unmeasured client's row is off from the start; a server's is not touched
    setup();
    estest::image_sha = std::string(64, '1');
    entity_nav_boot();
    CHECK(rows_off_has(kNavRow) && status_now().available == 0, "entity nav boot: an unmeasured client's row is off");
    setup();
    fake::client_side = false;
    entity_nav_boot();
    CHECK(!rows_off_has(kNavRow), "entity nav boot: a server's row is left to its side");
    setup();
    entity_nav_boot();
    CHECK(!rows_off_has(kNavRow) && fake::raws.empty() && estest::tick_subscriptions == 0,
          "entity nav boot: a measured client's row stays, nothing scheduled");
}

void nav_refused_link() {
    setup();
    estest::refuse_label = kTabsLabel;
    const KilnOwner o = fake::owner("mod:refused-link");
    const Nav n(3);
    CHECK(status_now().available == 1, "entity nav refused link: available while the link is only scheduled");
    const uint64_t s = begin(o, 500, NPC, n);
    CHECK(s != 0 && events.empty(), "entity nav refused link: a session begins while the link is scheduled");
    estest::tick();
    const KilnUiEntityNavStatus st = status_now();
    CHECK(ended_with(KILN_UI_ENTITY_NAV_END_UNAVAILABLE) && events.size() == 1 && events[0].e.session == s &&
              st.available == 0 && std::strstr(st.reason, "kiln.hooks refused") && rows_off_has(kNavRow) &&
              estest::installed(),
          "entity nav refused link: the session ends UNAVAILABLE in that tick, status and the row say why; the open "
          "path's own hooks are in ('%.60s')",
          st.reason);
    uint64_t again = 9;
    CHECK(begin_rc(o, 500, NPC, &n.nav, &again) == KILN_ERR_UNAVAILABLE && again == 0,
          "entity nav refused link: later sessions -> UNAVAILABLE");
}

void nav_arguments() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:args");
    const Nav n(3);
    uint64_t s = 5;
    CHECK(begin_rc(0, 500, NPC, &n.nav, &s) == KILN_ERR_INVALID_ARGUMENT && s == 0 &&
              begin_rc(o, 0, NPC, &n.nav, &s) == KILN_ERR_INVALID_ARGUMENT &&
              begin_rc(o, 500, 0, &n.nav, &s) == KILN_ERR_INVALID_ARGUMENT &&
              begin_rc(o, 500, NPC, &n.nav, &s, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_begin(o, 500, NPC, &n.nav, &on_event, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT &&
              begin_rc(o, 500, NPC, nullptr, &s) == KILN_ERR_INVALID_ARGUMENT,
          "entity nav arguments: owner, target, screen 0, no events, no session, no nav -> INVALID_ARGUMENT, *session 0");
    const auto refused = [&](const KilnUiEntityNav& nav) {
        uint64_t id = 3;
        return begin_rc(o, 500, NPC, &nav, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0;
    };
    Nav small(3), none(3), many(KILN_UI_ENTITY_NAV_MAX + 1), full(KILN_UI_ENTITY_NAV_MAX), past(3, 3);
    small.nav.size = sizeof small.nav - 1;
    none.nav.count = 0;
    CHECK(refused(small.nav) && refused(none.nav) && refused(many.nav) && refused(past.nav),
          "entity nav arguments: a nav record too small, no entries, more than %u, a selection not below the count -> "
          "INVALID_ARGUMENT",
          KILN_UI_ENTITY_NAV_MAX);
    const char* null_label[] = {"A", nullptr};
    const std::string long_label(KILN_UI_ENTITY_NAV_LABEL + 1, 'x');
    const std::string longest(KILN_UI_ENTITY_NAV_LABEL, 'y');
    const char* empty[] = {"A", ""};
    const char* too_long[] = {"A", long_label.c_str()};
    const char* not_utf8[] = {"A", "\xff\xfe"};
    const char* twice[] = {"Survivor", "Survivor"};
    KilnUiEntityNav v{sizeof(KilnUiEntityNav), 2, 0, 0, null_label};
    const bool a = refused(v);
    v.labels = empty;
    const bool b = refused(v);
    v.labels = too_long;
    const bool c = refused(v);
    v.labels = not_utf8;
    const bool d = refused(v);
    v.labels = twice;
    const bool e = refused(v);
    CHECK(a && b && c && d && e && text::usage("mod:args").charged == 0,
          "entity nav arguments: a label NULL, empty, over %u bytes, not UTF-8 or the same as another -> "
          "INVALID_ARGUMENT, nothing charged to the mod's text",
          KILN_UI_ENTITY_NAV_LABEL);
    const char* edge[] = {"Ä Überlebende", longest.c_str()};
    v.labels = edge;
    uint64_t ok = 0;
    CHECK(begin_rc(o, 500, NPC, &v, &ok) == KILN_OK && ok != 0 && T()->nav_end(o, ok) == KILN_OK,
          "entity nav arguments: UTF-8 labels up to %u bytes are taken", KILN_UI_ENTITY_NAV_LABEL);
    const uint64_t biggest = begin(o, 500, NPC, full);
    CHECK(biggest != 0 && T()->nav_end(o, biggest) == KILN_OK, "entity nav arguments: %u entries are taken",
          KILN_UI_ENTITY_NAV_MAX);
    uint64_t k = 4;
    CHECK(begin_rc(o, 500, KILN_UI_ENTITY_SCREEN_STORAGE_CHEST, &n.nav, &k) == KILN_ERR_UNAVAILABLE && k == 0 &&
              begin_rc(o, 500, 99, &n.nav, &k) == KILN_ERR_UNAVAILABLE &&
              begin_rc(o, 500, 64, &n.nav, &k) == KILN_ERR_UNAVAILABLE,
          "entity nav arguments: a screen without the crafting bar (a chest, an unknown kind) -> UNAVAILABLE");
    const KilnOwner gone = fake::owner("mod:gone");
    fake::revoke(gone);
    CHECK(begin_rc(gone, 500, NPC, &n.nav, &k) == KILN_ERR_REVOKED && k == 0, "entity nav arguments: a retired owner -> REVOKED");
    // one session for the whole client
    const uint64_t first = begin(o, 500, NPC, n);
    const KilnOwner other = fake::owner("mod:other");
    const Nav theirs(2, 0, "Theirs ");
    uint64_t second = 6;
    CHECK(first != 0 && begin_rc(other, 600, STATION, &theirs.nav, &second) == KILN_ERR_BUFFER_TOO_SMALL && second == 0 &&
              text::usage("mod:other").charged == 0 && status_now().open == 1,
          "entity nav arguments: a second session -> BUFFER_TOO_SMALL (one at a time), its labels not charged");
    uint64_t id = 8;
    CHECK(T()->nav_set(other, first, &theirs.nav) == KILN_ERR_NOT_FOUND &&
              T()->nav_set(o, first + 1, &theirs.nav) == KILN_ERR_NOT_FOUND &&
              T()->nav_set(0, first, &theirs.nav) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_set(o, first, nullptr) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_end(other, first) == KILN_ERR_NOT_FOUND && T()->nav_end(o, 0) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_switch(other, first, 600, STATION, &estest::on_done, nullptr, &id) == KILN_ERR_NOT_FOUND && id == 0 &&
              T()->nav_switch(o, first, 600, STATION, nullptr, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_switch(o, first, 600, STATION, &estest::on_done, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_switch(o, first, 0, STATION, &estest::on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT &&
              T()->nav_switch(o, first, 600, KILN_UI_ENTITY_SCREEN_FACTORY, &estest::on_done, nullptr, &id) ==
                  KILN_ERR_UNAVAILABLE &&
              id == 0,
          "entity nav arguments: set, switch and end of another owner's or an unknown session -> NOT_FOUND; zeros and "
          "NULLs -> INVALID_ARGUMENT; a switch to a screen without the bar -> UNAVAILABLE");
    CHECK(T()->nav_end(o, first) == KILN_OK && T()->nav_end(o, first) == KILN_ERR_NOT_FOUND,
          "entity nav arguments: an ended session is not found again");
    CHECK(events.empty() && estest::setter_calls.empty(), "entity nav arguments: no event before a UI tick, nothing asked");
    estest::tick();
    CHECK(count_of(KILN_UI_ENTITY_NAV_ENDED) == 3 && count_of(KILN_UI_ENTITY_NAV_SHOWN) == 0,
          "entity nav arguments: each ended session's ENDED comes at the UI tick (%zu)", events.size());
}

void nav_shows() {
    setup();
    CHECK(prepared(), "entity nav shows: linked");
    const KilnOwner o = fake::owner("mod:warehouse");
    const Nav n(10);
    int user = 1;
    game_sel = 3;  // the player last left an NPC's screen on its Backpack tab
    const uint64_t s = begin(o, 500, NPC, n, &user);
    CHECK(s != 0 && status_now().open == 1 && events.empty(), "entity nav shows: a session over NPC 500 waits for its screen");
    frame();
    CHECK(!bar.drawn && events.empty(), "entity nav shows: no screen, no bar, no event");
    const uint64_t req = open(o, s, 500, NPC);
    CHECK(req != 0, "entity nav shows: the session opens its screen (a switch to its own entity)");
    estest::update();
    CHECK(play_mem[estest::kHudAt] == kNpc && get32(play_mem, estest::kTargetAt) == 500 && events.empty(),
          "entity nav shows: the update asked the game for the screen; SHOWN waits for the UI tick");
    const size_t writes_before = estest::writes.size();
    frame();
    CHECK(kiln_bar(n, 0) && bar.style == 0x8c && bar.frame_part == 0x100 && bar.alpha == 1.0f,
          "entity nav shows: the header draws the mod's ten entries with the game's look (style %#x, frame part %#x, "
          "alpha %.1f), shown, no markers, the first selected, Kiln's selection (%zu entries)",
          bar.style, bar.frame_part, bar.alpha, bar.labels.size());
    size_t sel_writes = 0;
    for (size_t i = writes_before; i < estest::writes.size(); ++i) sel_writes += estest::writes[i].at == addr(&game_sel);
    CHECK(game_sel == 0 && sel_writes == 1,
          "entity nav shows: the screen's own selection is put back on its crafting menu (was the Backpack tab)");
    CHECK(events.size() == 1 && events[0].e.kind == KILN_UI_ENTITY_NAV_SHOWN && events[0].e.session == s &&
              events[0].e.target == 500 && events[0].e.screen == NPC && events[0].e.selected == 0 && events[0].e.why == 0 &&
              events[0].reason.empty() && events[0].user == &user && events[0].e.size == sizeof(KilnUiEntityNavEvent),
          "entity nav shows: SHOWN at the UI tick with session, target, screen, selection and user");
    for (int i = 0; i < 6; ++i) step();
    CHECK(estest::ended(req, KILN_UI_ENTITY_SCREEN_OPENED) && kiln_bar(n, 0) && events.size() == 1,
          "entity nav shows: the open request answers OPENED; the mod's bar every frame, no more events");
    size_t later = 0;
    for (const auto& w : estest::writes) later += w.at == addr(&game_sel);
    CHECK(later == 1, "entity nav shows: the screen's selection is written only when it is not on its crafting menu");
    // a screen already up counts
    setup();
    prepared();
    put32(play_mem, estest::kTargetAt, 500);
    put32(play_mem, estest::kWorkshopAt, estest::kNpcWorkshop);
    play_mem[estest::kHudAt] = kNpc;
    const KilnOwner o2 = fake::owner("mod:up");
    const uint64_t s2 = begin(o2, 500, NPC, n);
    step();
    CHECK(s2 != 0 && count_of(KILN_UI_ENTITY_NAV_SHOWN) == 1 && kiln_bar(n, 0) && estest::setter_calls.empty(),
          "entity nav shows: a screen already up about the entity shows the session without asking the game");
    // another entity's play data and another screen are not the session's
    setup();
    prepared();
    const KilnOwner o3 = fake::owner("mod:else");
    const uint64_t s3 = begin(o3, 500, NPC, n);
    put32(play_mem, estest::kTargetAt, 600);
    put32(play_mem, estest::kWorkshopAt, estest::kStationWorkshop);
    play_mem[estest::kHudAt] = kStation;
    step();
    estest::update(estest::other_mem, estest::kOther);
    CHECK(s3 != 0 && events.empty() && game_bar(kStation),
          "entity nav shows: a station's screen or another player's update does not show an NPC session");
}

void nav_selection() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:pick");
    const Nav n(10);
    const uint64_t s = show(o, 500, NPC, n);
    CHECK(s != 0 && events.size() == 1, "entity nav selection: shown");
    input = +1;  // E or RB
    frame();
    CHECK(bar.sel == 1 && events.size() == 2 && events[1].e.kind == KILN_UI_ENTITY_NAV_SELECTED &&
              events[1].e.selected == 1 && events[1].e.session == s && events[1].e.target == 500,
          "entity nav selection: the game's next-tab input moves Kiln's selection; SELECTED 1 at the UI tick");
    frame();
    CHECK(kiln_bar(n, 1) && events.size() == 2, "entity nav selection: the next frame draws entry 1 selected, no event");
    click = 9;
    frame();
    CHECK(events.size() == 3 && events[2].e.selected == 9, "entity nav selection: a mouse pick of the last entry -> SELECTED 9");
    input = +1;
    frame();
    CHECK(bar.sel == 9 && events.size() == 3, "entity nav selection: past the last entry the game clamps: no event");
    input = -1;  // Q or LB
    frame();
    CHECK(events.size() == 4 && events[3].e.selected == 8, "entity nav selection: the previous-tab input -> SELECTED 8");
    CHECK(game_sel == 0, "entity nav selection: the screen's own selection stays on its crafting menu");
    // the mod's new labels (a language change) and selection: no SELECTED
    const Nav german(10, 2, "Überlebende ");
    CHECK(T()->nav_set(o, s, &german.nav) == KILN_OK, "entity nav selection: nav_set OK");
    frame();
    CHECK(kiln_bar(german, 2) && events.size() == 4,
          "entity nav selection: nav_set's labels and selection from the next frame, without SELECTED");
    const Nav three(3, 0, "Wing ");
    CHECK(T()->nav_set(o, s, &three.nav) == KILN_OK, "entity nav selection: nav_set to fewer entries OK");
    frame();
    CHECK(kiln_bar(three, 0) && events.size() == 4, "entity nav selection: three entries now, the first selected");
    // the mod answers a pick by ending the session from its event
    KilnResult rc = KILN_ERR_INTERNAL;
    on_event_once = [&](const KilnUiEntityNavEvent*) { rc = T()->nav_end(o, s); };
    click = 2;
    frame();
    CHECK(rc == KILN_OK && events.size() == 5 && events[4].e.selected == 2, "entity nav selection: nav_end inside SELECTED");
    frame();
    CHECK(ended_with(KILN_UI_ENTITY_NAV_END_BY_MOD) && game_bar() && game_sel == 0,
          "entity nav selection: ENDED BY_MOD next tick; the game's own bar, on its crafting menu");
}

void nav_switch() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:switch");
    const Nav n(10);
    const uint64_t s = show(o, 500, NPC, n);
    // the player picks survivor 2: the mod switches the session's screen to it from the event
    KilnResult rc = KILN_ERR_INTERNAL;
    uint64_t req = 0;
    on_event_once = [&](const KilnUiEntityNavEvent* e) {
        rc = T()->nav_switch(o, e->session, kSurvivor2, NPC, &estest::on_done, nullptr, &req);
    };
    click = 1;
    frame();
    CHECK(s != 0 && rc == KILN_OK && req != 0 && events.back().e.kind == KILN_UI_ENTITY_NAV_SELECTED,
          "entity nav switch: nav_switch from SELECTED OK");
    for (int i = 0; i < 8; ++i) step();
    CHECK(estest::ended(req, KILN_UI_ENTITY_SCREEN_OPENED) && get32(play_mem, estest::kTargetAt) == kSurvivor2 &&
              play_mem[estest::kHudAt] == kNpc && kiln_bar(n, 1) && count_of(KILN_UI_ENTITY_NAV_ENDED) == 0 &&
              status_now().open == 1,
          "entity nav switch: survivor 2's screen OPENED; the session follows it, still the mod's bar (entry 1 selected), "
          "not ended");
    click = 4;
    frame();
    CHECK(events.back().e.kind == KILN_UI_ENTITY_NAV_SELECTED && events.back().e.target == kSurvivor2 &&
              events.back().e.screen == NPC,
          "entity nav switch: later events are about survivor 2");
    // to a station's screen and back, still the same session
    const uint64_t to_station = open(o, s, 600, STATION);
    for (int i = 0; i < 8; ++i) step();
    CHECK(to_station != 0 && estest::ended(to_station, KILN_UI_ENTITY_SCREEN_OPENED) && play_mem[estest::kHudAt] == kStation &&
              kiln_bar(n, 4) && bar.frame_part == 0x101 && count_of(KILN_UI_ENTITY_NAV_ENDED) == 0,
          "entity nav switch: to a station's screen: the station's look (frame part %#x), the mod's entries, same session",
          bar.frame_part);
    click = 0;
    frame();
    CHECK(events.back().e.screen == STATION && events.back().e.target == 600 && events.back().e.selected == 0,
          "entity nav switch: SELECTED about the station");
    const uint64_t back = open(o, s, 500, NPC);
    for (int i = 0; i < 8; ++i) step();
    CHECK(estest::ended(back, KILN_UI_ENTITY_SCREEN_OPENED) && play_mem[estest::kHudAt] == kNpc && kiln_bar(n, 0) &&
              count_of(KILN_UI_ENTITY_NAV_ENDED) == 0 && count_of(KILN_UI_ENTITY_NAV_SHOWN) == 1,
          "entity nav switch: back to the NPC, still the one session (one SHOWN, no ENDED)");
    // a switch the game cannot open: the screen goes back, the session ends CLOSED
    estest::world[702] = 0;  // an entity without a workshop
    const uint64_t bad = open(o, s, 702, NPC);
    for (int i = 0; i < 10; ++i) step();
    CHECK(bad != 0 && estest::result_of(bad) && estest::result_of(bad)->r.status == KILN_UI_ENTITY_SCREEN_NOT_OPENED &&
              ended_with(KILN_UI_ENTITY_NAV_END_CLOSED),
          "entity nav switch: a switch the game cannot open closes the screen: NOT_OPENED, the session ENDED CLOSED");
}

void nav_ends() {
    // the player's back (and death or a teleport: the HUD changes the same way)
    for (const uint8_t to : {kInGame, estest::kNoUi, uint8_t{22}}) {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:closed");
        const Nav n(4);
        const uint64_t s = show(o, 500, NPC, n);
        play_mem[estest::kHudAt] = to;
        step();
        CHECK(s != 0 && ended_with(KILN_UI_ENTITY_NAV_END_CLOSED) && events.back().e.session == s &&
                  status_now().open == 0,
              "entity nav ends: the HUD on screen %u ends the session CLOSED at the UI tick", to);
        play_mem[estest::kHudAt] = kNpc;
        header(kNpc);
        CHECK(game_bar(), "entity nav ends: the game's own bar is back");
        for (int i = 0; i < 3; ++i) step();
        CHECK(count_of(KILN_UI_ENTITY_NAV_ENDED) == 1, "entity nav ends: nothing after ENDED");
    }
    // another interaction: the same HUD about another entity
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:other-target");
    const Nav n(4);
    show(o, 500, NPC, n);
    put32(play_mem, estest::kTargetAt, kSurvivor2);
    step();
    CHECK(ended_with(KILN_UI_ENTITY_NAV_END_CLOSED) && game_bar(),
          "entity nav ends: another entity's screen (another interaction) ends it CLOSED, the game's bar");
    // the world changes; no local player
    for (const bool menu : {false, true}) {
        setup();
        prepared();
        const KilnOwner w = fake::owner("mod:world");
        show(w, 500, NPC, n);
        if (menu)
            fake::client.local_player = 0;
        else
            ++fake::client.session;
        estest::tick();
        CHECK(ended_with(KILN_UI_ENTITY_NAV_END_WORLD_CHANGED),
              "entity nav ends: %s ends the session WORLD_CHANGED at the UI tick",
              menu ? "no local player (back to the menu)" : "another client world");
    }
    // never shown
    setup();
    prepared();
    const KilnOwner ns = fake::owner("mod:never");
    begin(ns, 500, NPC, n);
    for (uint32_t i = 1; i < KILN_UI_ENTITY_NAV_WAIT_FRAMES; ++i) step();
    const bool waited = events.empty();
    step();
    CHECK(waited && ended_with(KILN_UI_ENTITY_NAV_END_NOT_SHOWN) && events.size() == 1,
          "entity nav ends: a screen that does not show in %u UI frames ends it NOT_SHOWN", KILN_UI_ENTITY_NAV_WAIT_FRAMES);
    // ended by the mod: the screen stays, the game's bar is back at the next frame
    setup();
    prepared();
    const KilnOwner m = fake::owner("mod:by-mod");
    const uint64_t s = show(m, 500, NPC, n);
    CHECK(T()->nav_end(m, s) == KILN_OK, "entity nav ends: nav_end OK");
    frame();
    CHECK(ended_with(KILN_UI_ENTITY_NAV_END_BY_MOD) && game_bar() && play_mem[estest::kHudAt] == kNpc,
          "entity nav ends: BY_MOD; the screen stays up with the game's own bar");
    const uint64_t next = begin(m, 500, NPC, n);
    step();
    CHECK(next != 0 && next != s && kiln_bar(n, 0) && count_of(KILN_UI_ENTITY_NAV_SHOWN) == 2,
          "entity nav ends: a new session after it takes the screen up already");
    // a retired owner: no call, the game's bar back; its queued events dropped
    setup();
    prepared();
    const KilnOwner r = fake::owner("mod:revoked");
    const uint64_t rs = show(r, 500, NPC, n);
    const size_t before = events.size();
    T()->nav_end(r, rs);
    fake::revoke(r);
    for (int i = 0; i < 3; ++i) step();
    CHECK(rs != 0 && events.size() == before && game_bar() && status_now().open == 0,
          "entity nav ends: a revoked owner's session goes without a call (its queued ENDED too); the game's bar");
    const KilnOwner r2 = fake::owner("mod:revoked2");
    show(r2, 500, NPC, n);
    const size_t before2 = events.size();
    fake::revoke(r2);
    step();
    CHECK(events.size() == before2 && game_bar() && status_now().open == 0,
          "entity nav ends: revoked while shown: no call, the game's bar at the next frame");
}

// kiln#181 reopened (bisdat's review of 32.16): a switch the mod queues (from SELECTED, the usual answer to a pick) waits
// for the next player-UI update to be asked. A close of the session's screen before that update (the player's back or
// Escape, the game's own close, another interaction) ends the session CLOSED and drops its switches the game was not
// asked for yet: the game is never asked, the HUD stays as the close left it. With nothing closed, queued switches open
// in order as before; a request that is not the session's switch is not touched.
struct Queued {
    uint64_t session = 0;
    std::vector<uint64_t> reqs;  // the session's switches, in the order queued
    size_t setters = 0;          // the setter's calls when they were queued
};
// A session shown over NPC 500; the player picks entry 1 and the mod answers with a switch to each of `to`, in order.
void queue_from_pick(Queued& q, KilnOwner o, const Nav& n, const std::vector<std::pair<uint32_t, uint32_t>>& to) {
    q.session = show(o, 500, NPC, n);
    on_event_once = [&q, o, to](const KilnUiEntityNavEvent* e) {
        for (const auto& [target, screen] : to) q.reqs.push_back(open(o, e->session, target, screen));
    };
    click = 1;
    frame();
    q.setters = estest::setter_calls.size();
}
bool queued(const Queued& q, size_t n) {
    if (!q.session || q.reqs.size() != n || estest::status_now().pending != n || status_now().open != 1) return false;
    for (const uint64_t r : q.reqs)
        if (!r || estest::result_of(r)) return false;
    return events.back().e.kind == KILN_UI_ENTITY_NAV_SELECTED;
}
// Each of the session's switches ended NOT_OPENED (REPLACED, with the close's words) and the game was asked for no more
// than `asked` other screens since they were queued; the session ENDED CLOSED, its last event, none open.
bool dropped(const Queued& q, size_t asked = 0) {
    for (const uint64_t r : q.reqs)
        if (!estest::ended(r, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_REPLACED) ||
            !std::strstr(estest::result_of(r)->reason.c_str(), "closed"))
            return false;
    return estest::setter_calls.size() == q.setters + asked && ended_with(KILN_UI_ENTITY_NAV_END_CLOSED) &&
           last()->e.session == q.session && status_now().open == 0;
}
size_t got_at(uint64_t id) {  // where id's done() came in the order of every done()
    for (size_t i = 0; i < estest::got.size(); ++i)
        if (estest::got[i].r.id == id) return i;
    return SIZE_MAX;
}
// kiln.client's answer, with `between` run once first: the game's thread running its update while a call on another
// thread is between nav_switch's look at the session and request()'s lock (request() asks kiln.client there)
std::function<void()> between;
bool client_between(ClientNow* out) {
    if (between) {
        auto f = std::move(between);
        between = nullptr;
        f();
    }
    *out = fake::client;
    return fake::have_client;
}

void nav_close_during_switch() {
    // bisdat's case (the player's back: the HUD on InGame), Escape to no UI, another screen; then the player back in play
    for (const uint8_t to : {kInGame, estest::kNoUi, uint8_t{22}}) {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:back-during-switch");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}});
        CHECK(queued(q, 1), "entity nav close during a switch (HUD %u): the switch from SELECTED queued, not asked", to);
        play_mem[estest::kHudAt] = to;
        for (int i = 0; i < 8; ++i) step();
        CHECK(dropped(q) && play_mem[estest::kHudAt] == to && get32(play_mem, estest::kTargetAt) != kSurvivor2,
              "entity nav close during a switch: the HUD on screen %u before the switch is asked ends the session CLOSED "
              "and the switch NOT_OPENED (REPLACED), the game never asked (hud=%u target=%u, setter calls +%zu, switch "
              "%s, open %u, ENDED %zu)",
              to, play_mem[estest::kHudAt], get32(play_mem, estest::kTargetAt), estest::setter_calls.size() - q.setters,
              estest::result_of(q.reqs[0]) ? "ended" : "waiting", status_now().open, count_of(KILN_UI_ENTITY_NAV_ENDED));
        play_mem[estest::kHudAt] = kInGame;  // back in play from the menu or the other screen
        for (int i = 0; i < 8; ++i) step();
        CHECK(estest::setter_calls.size() == q.setters && play_mem[estest::kHudAt] == kInGame &&
                  count_of(KILN_UI_ENTITY_NAV_ENDED) == 1,
              "entity nav close during a switch (HUD %u): back in play later, nothing opens", to);
    }
    // the game's own close: the NPC went away (its update cleared the target, its UI frame went back to the HUD); the
    // mod's switch comes after that frame, before the next update
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:npc-gone");
        const Nav n(2);
        Queued q;
        q.session = show(o, 500, NPC, n);
        estest::world.erase(500);
        step();
        const bool game_closed = play_mem[estest::kHudAt] == kInGame && get32(play_mem, estest::kTargetAt) == 0 &&
                                 count_of(KILN_UI_ENTITY_NAV_ENDED) == 0 && status_now().open == 1;
        q.reqs.push_back(open(o, q.session, kSurvivor2, NPC));
        q.setters = estest::setter_calls.size();
        for (int i = 0; i < 8; ++i) step();
        CHECK(game_closed && q.reqs[0] && dropped(q) && play_mem[estest::kHudAt] == kInGame,
              "entity nav close during a switch: the game closed the screen (its NPC gone) before the switch was asked: "
              "CLOSED, the switch NOT_OPENED, the game never asked (hud=%u, setter calls +%zu)",
              play_mem[estest::kHudAt], estest::setter_calls.size() - q.setters);
    }
    // The source NPC disappears before the very update that would ask the switch: target maintenance is AFTER the
    // merge point, so the stale HUD/target alone must not let the switch hide the game's close.
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:npc-gone-same-update");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}, {600, STATION}});
        estest::world.erase(500);
        for (int i = 0; i < 12; ++i) step();
        CHECK(dropped(q) && play_mem[estest::kHudAt] == kInGame && get32(play_mem, estest::kTargetAt) == 0,
              "entity nav close during a switch: NPC vanishes in the dispatch update: CLOSED once, both switches "
              "NOT_OPENED/REPLACED, no native open (setter calls +%zu)", estest::setter_calls.size() - q.setters);
    }
    // A component disappearing is not itself a close: if the entity is still there and the game keeps its screen,
    // wait rather than inventing CLOSED; the accepted switch retains its existing bounded refusal.
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:source-component-gone");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}});
        estest::world[500] = 0;
        for (uint32_t i = 0; i < KILN_UI_ENTITY_SCREENS_FRAMES + 2; ++i) step();
        CHECK(estest::setter_calls.size() == q.setters && count_of(KILN_UI_ENTITY_NAV_ENDED) == 0 &&
                  estest::ended(q.reqs[0], KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NO_UPDATE),
              "entity nav source probe: missing component alone does not invent a close or dispatch a switch");
    }
    // An explicit mod end releases the bar, not its accepted screen requests (32.16 compatibility).
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:end-queued");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}});
        CHECK(T()->nav_end(o, q.session) == KILN_OK, "entity nav mod end: queued switch, end accepted");
        for (int i = 0; i < 12; ++i) step();
        CHECK(ended_with(KILN_UI_ENTITY_NAV_END_BY_MOD) && estest::ended(q.reqs[0], KILN_UI_ENTITY_SCREEN_OPENED) &&
                  estest::setter_calls.size() == q.setters + 1 && status_now().open == 0 && game_bar(),
              "entity nav mod end: queued switch still opens with the game's bar, one BY_MOD, no stale session");
    }
    // another interaction: the game's own screen event (handled before the merge point) put the player's station up
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:interaction");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}});
        put32(play_mem, estest::kTargetAt, 600);
        put32(play_mem, estest::kWorkshopAt, estest::kStationWorkshop);
        play_mem[estest::kHudAt] = kStation;
        for (int i = 0; i < 8; ++i) step();
        CHECK(dropped(q) && play_mem[estest::kHudAt] == kStation && get32(play_mem, estest::kTargetAt) == 600 &&
                  game_bar(kStation),
              "entity nav close during a switch: another interaction (the player's station) before the switch was asked: "
              "CLOSED, the switch NOT_OPENED, the player's screen stays with the game's bar (hud=%u target=%u)",
              play_mem[estest::kHudAt], get32(play_mem, estest::kTargetAt));
    }
    // the world ends or another begins with the switch queued: nothing asked, both end WORLD_CHANGED
    for (const bool menu : {false, true}) {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:disconnect");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}});
        if (menu)
            fake::client.local_player = 0;
        else
            ++fake::client.session;
        for (int i = 0; i < 8; ++i) step();
        CHECK(estest::ended(q.reqs[0], KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED) &&
                  estest::setter_calls.size() == q.setters && ended_with(KILN_UI_ENTITY_NAV_END_WORLD_CHANGED) &&
                  status_now().open == 0,
              "entity nav close during a switch: %s with the switch queued: nothing asked, the switch NOT_OPENED and the "
              "session ENDED, both WORLD_CHANGED",
              menu ? "no local player (a disconnect, back to the menu)" : "another client world");
    }
    // two switches queued, then the back: both dropped, one ENDED
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:two-back");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}, {600, STATION}});
        CHECK(queued(q, 2), "entity nav close during a switch: two switches queued from SELECTED");
        play_mem[estest::kHudAt] = kInGame;
        for (int i = 0; i < 12; ++i) step();
        CHECK(dropped(q) && play_mem[estest::kHudAt] == kInGame && get32(play_mem, estest::kTargetAt) == 0,
              "entity nav close during a switch: two queued switches and the back: the session CLOSED once, both switches "
              "NOT_OPENED, the game never asked (setter calls +%zu)",
              estest::setter_calls.size() - q.setters);
    }
    // two switches queued and nothing closes: both open in order and the session follows each (the normal path)
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:two-open");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}, {600, STATION}});
        for (int i = 0; i < 16; ++i) step();
        CHECK(estest::ended(q.reqs[0], KILN_UI_ENTITY_SCREEN_OPENED) &&
                  estest::ended(q.reqs[1], KILN_UI_ENTITY_SCREEN_OPENED) && got_at(q.reqs[0]) < got_at(q.reqs[1]) &&
                  estest::setter_calls.size() == q.setters + 2 && play_mem[estest::kHudAt] == kStation &&
                  get32(play_mem, estest::kTargetAt) == 600 && kiln_bar(n, 1) && bar.frame_part == 0x101 &&
                  count_of(KILN_UI_ENTITY_NAV_ENDED) == 0 && count_of(KILN_UI_ENTITY_NAV_SHOWN) == 1 &&
                  status_now().open == 1,
              "entity nav close during a switch: two queued switches with nothing closed: both OPENED in order, the "
              "session follows to the station with the mod's bar, not ended");
        click = 0;
        frame();
        CHECK(events.back().e.kind == KILN_UI_ENTITY_NAV_SELECTED && events.back().e.target == 600 &&
                  events.back().e.screen == STATION,
              "entity nav close during a switch: then a pick is about the station");
    }
    // another mod's request is not the session's switch: the close drops the switch only; that request opens as asked
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:session");
        const KilnOwner other = fake::owner("mod:other-open");
        const Nav n(2);
        Queued q;
        uint64_t theirs = 0;
        q.session = show(o, 500, NPC, n);
        on_event_once = [&](const KilnUiEntityNavEvent* e) {
            q.reqs.push_back(open(o, e->session, kSurvivor2, NPC));
            theirs = estest::ask(other, 600, STATION);
        };
        click = 1;
        frame();
        q.setters = estest::setter_calls.size();
        play_mem[estest::kHudAt] = kInGame;
        for (int i = 0; i < 8; ++i) step();
        CHECK(theirs != 0 && dropped(q, 1) && estest::setter_calls.back().screen == kStation &&
                  estest::ended(theirs, KILN_UI_ENTITY_SCREEN_OPENED) && play_mem[estest::kHudAt] == kStation &&
                  get32(play_mem, estest::kTargetAt) == 600 && game_bar(kStation),
              "entity nav close during a switch: the close drops the session's switch only; another mod's queued request "
              "is asked and OPENED (the station, with the game's bar)");
    }
    // the mod opens a new session from ENDED: the new session and its open (a switch of the new session) go as usual
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:reopen");
        const Nav n(2);
        Queued q;
        queue_from_pick(q, o, n, {{kSurvivor2, NPC}});
        uint64_t again = 0, again_open = 0;
        on_event_once = [&](const KilnUiEntityNavEvent* e) {
            if (e->kind != KILN_UI_ENTITY_NAV_ENDED) return;
            again = begin(o, 600, STATION, n);
            again_open = open(o, again, 600, STATION);
        };
        play_mem[estest::kHudAt] = kInGame;
        for (int i = 0; i < 12; ++i) step();
        CHECK(estest::ended(q.reqs[0], KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_REPLACED) &&
                  again != 0 && again != q.session && again_open != 0 &&
                  estest::ended(again_open, KILN_UI_ENTITY_SCREEN_OPENED) && play_mem[estest::kHudAt] == kStation &&
                  get32(play_mem, estest::kTargetAt) == 600 && kiln_bar(n, 0) && status_now().open == 1 &&
                  count_of(KILN_UI_ENTITY_NAV_SHOWN) == 2 && events.back().e.session == again,
              "entity nav close during a switch: a new session the mod opens from ENDED shows over its own screen (its "
              "open from the HUD is asked as usual)");
    }
    // a switch from another thread while the game's update sees the close: the update between nav_switch's look at the
    // session and the queueing ends the session CLOSED; the switch is refused NOT_FOUND, never queued or asked
    {
        setup();
        prepared();
        const KilnOwner o = fake::owner("mod:racing");
        const Nav n(2);
        const uint64_t s = show(o, 500, NPC, n);
        const size_t setters = estest::setter_calls.size(), dones = estest::got.size();
        between = [] {
            play_mem[estest::kHudAt] = kInGame;
            estest::update();
        };
        Env& e = env();
        const auto client_before = e.client;
        e.client = &client_between;
        uint64_t id = 9;
        const KilnResult rc = T()->nav_switch(o, s, kSurvivor2, NPC, &estest::on_done, nullptr, &id);
        e.client = client_before;
        for (int i = 0; i < 8; ++i) step();
        CHECK(s != 0 && !between && rc == KILN_ERR_NOT_FOUND && id == 0 && estest::setter_calls.size() == setters &&
                  estest::got.size() == dones && ended_with(KILN_UI_ENTITY_NAV_END_CLOSED) &&
                  play_mem[estest::kHudAt] == kInGame && estest::status_now().pending == 0,
              "entity nav close during a switch: a switch on another thread as the update sees the back: NOT_FOUND "
              "(rc %d, id %llu), never queued or asked (setter calls +%zu), the session CLOSED",
              static_cast<int>(rc), static_cast<unsigned long long>(id), estest::setter_calls.size() - setters);
    }
}

void nav_faults() {
    const Nav n(5);
    // the push faults on its first entry: the game's entries back in that frame, the session FAILED, off
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:fault");
    show(o, 500, NPC, n);
    push_faults = true;
    frame();
    const KilnUiEntityNavStatus st = status_now();
    CHECK(game_bar() && ended_with(KILN_UI_ENTITY_NAV_END_FAILED) && st.available == 0 &&
              std::strstr(st.reason, "push faulted") && rows_off_has(kNavRow) && !entnav::g_on.load(),
          "entity nav faults: a push fault: the game's own entries in that frame, ENDED FAILED, off for the session, the "
          "row off ('%.60s')",
          st.reason);
    push_faults = false;
    frame();
    uint64_t again = 4;
    CHECK(game_bar() && begin_rc(o, 500, NPC, &n.nav, &again) == KILN_ERR_UNAVAILABLE && again == 0,
          "entity nav faults: after it the game's bar and no session");
    CHECK(fake::logged("navigation sessions are off for this session") == 1, "entity nav faults: logged once");
    // part-way: the frame shows what was pushed with Kiln's selection
    setup();
    prepared();
    const KilnOwner p = fake::owner("mod:part");
    show(p, 500, NPC, n);
    pushes = 0;
    push_fault_at = 3;
    frame();
    CHECK(bar.labels.size() == 3 && bar.sel_ptr == addr(&entnav::g_sel) && ended_with(KILN_UI_ENTITY_NAV_END_FAILED),
          "entity nav faults: a fault on the fourth push: three of Kiln's entries with Kiln's selection, then FAILED");
    // the list's count cannot be written
    setup();
    prepared();
    const KilnOwner w = fake::owner("mod:write");
    show(w, 500, NPC, n);
    estest::write_fault_at = addr(&list.count);
    frame();
    CHECK(game_bar() && ended_with(KILN_UI_ENTITY_NAV_END_FAILED),
          "entity nav faults: a fault writing the list: the game's bar as it was, FAILED");
    // the screen's own selection cannot be written
    setup();
    prepared();
    const KilnOwner g2 = fake::owner("mod:sel");
    show(g2, 500, NPC, n);
    game_sel = 2;
    estest::write_fault_at = addr(&game_sel);
    frame();
    CHECK(kiln_bar(n, 0) && ended_with(KILN_UI_ENTITY_NAV_END_FAILED),
          "entity nav faults: a fault writing the screen's selection: that frame Kiln's bar, then FAILED");
    estest::write_fault_at = 0;
    frame();
    CHECK(game_bar(), "entity nav faults: then the game's bar");
    // a mod's event callback that throws: logged; the session goes on
    setup();
    prepared();
    const KilnOwner t = fake::owner("mod:throws");
    const uint64_t ts = show(t, 500, NPC, n, nullptr, &throwing_event);
    click = 2;
    frame();
    frame();
    CHECK(ts != 0 && events.size() == 2 && events[1].e.kind == KILN_UI_ENTITY_NAV_SELECTED &&
              fake::logged("event callback of mod:throws faulted") == 2 && kiln_bar(n, 2),
          "entity nav faults: a throwing event callback is logged each time; the session goes on");
    // the open path goes off (a fault writing the play data on a switch): the session ends UNAVAILABLE with it
    setup();
    prepared();
    const KilnOwner b = fake::owner("mod:base");
    const uint64_t bs = show(b, 500, NPC, n);
    estest::write_fault_at = addr(play_mem) + estest::kWorkshopAt;
    const uint64_t req = open(b, bs, kSurvivor2, NPC);
    for (int i = 0; i < 3; ++i) step();
    const KilnUiEntityNavStatus bst = status_now();
    CHECK(req != 0 && ended_with(KILN_UI_ENTITY_NAV_END_UNAVAILABLE) && std::strstr(last()->reason.c_str(), "went off") &&
              bst.available == 0 && std::strstr(bst.reason, "screens about an entity are off"),
          "entity nav faults: the open path off ends the session UNAVAILABLE; status says why ('%.60s')", bst.reason);
}

void nav_room() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:room");
    const Nav n(KILN_UI_ENTITY_NAV_MAX);
    show(o, 500, NPC, n);
    CHECK(KILN_UI_ENTITY_NAV_MAX <= 10 && kiln_bar(n, 0) && list.cap == 10 && past_room == 0,
          "entity nav room: %u entries (the most) fit the header's inline room of 10; no push past it",
          KILN_UI_ENTITY_NAV_MAX);
    {
        const Nav more(KILN_UI_ENTITY_NAV_MAX + 1);
        uint64_t s2 = 0;
        CHECK(begin_rc(fake::owner("mod:more"), 500, NPC, &more.nav, &s2) == KILN_ERR_INVALID_ARGUMENT && s2 == 0 &&
                  T()->nav_set(o, entnav::g->s.id, &more.nav) == KILN_ERR_INVALID_ARGUMENT,
              "entity nav room: one entry more than KILN_UI_ENTITY_NAV_MAX is refused (begin and set): INVALID_ARGUMENT");
    }
    ui_data = false;
    const size_t writes_before = estest::writes.size();
    frame();
    CHECK(!bar.drawn && estest::writes.size() == writes_before && count_of(KILN_UI_ENTITY_NAV_ENDED) == 0,
          "entity nav room: no UI data: the provider's null as it is (no bar), nothing written");
    ui_data = true;
    header(kStation);
    CHECK(game_bar(kStation), "entity nav room: the provider for another HUD screen than the session's: the game's bar");
    frame();
    CHECK(kiln_bar(n, 0), "entity nav room: the session's screen again: the mod's bar");
    // a list with less room than the session's entries (never on a measured build): nothing pushed past it, the game's
    // bar in that frame, the session ends UNAVAILABLE and the override is off (the reason says the room)
    list_room = 5;  // the game's own five NPC entries fit
    const size_t writes_before2 = estest::writes.size();
    frame();
    const KilnUiEntityNavStatus st = status_now();
    CHECK(past_room == 0 && game_bar() && estest::writes.size() == writes_before2 &&
              ended_with(KILN_UI_ENTITY_NAV_END_UNAVAILABLE) && std::strstr(last()->reason.c_str(), "room for 5") &&
              st.available == 0 && !entnav::g_on.load(),
          "entity nav room: a list with room for 5 of 10 entries: the game's bar, nothing written, ENDED UNAVAILABLE "
          "('%.80s'), off", last() ? last()->reason.c_str() : "");
    list_room = 10;
}

}  // namespace navtest

static void native_entity_nav_tests() {
    navtest::nav_table_and_install();
    navtest::nav_unavailable();
    navtest::nav_refused_link();
    navtest::nav_arguments();
    navtest::nav_shows();
    navtest::nav_selection();
    navtest::nav_switch();
    navtest::nav_ends();
    navtest::nav_close_during_switch();
    navtest::nav_faults();
    navtest::nav_room();
    CHECK(navtest::past_room == 0, "entity nav: no test pushed past the header's list room (the game's fatal stop)");
    entity_nav_reset_for_tests();
    Env& e = env();
    if (navtest::hook_raw_before) e.hook_raw = navtest::hook_raw_before;
    if (navtest::qualified_before) e.qualified = navtest::qualified_before;
    if (estest::write_before) e.write = estest::write_before;
    if (estest::hook_mid_before) e.hook_mid = estest::hook_mid_before;
    estest::v2_world = false;
}
