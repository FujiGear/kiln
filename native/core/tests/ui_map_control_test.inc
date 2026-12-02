// SPDX-License-Identifier: MIT
// Host tests of kiln.map v2 (GitHub issue 178): the map's screen state and its control (close with the game's own close,
// open with toggleHudScreen, the menu's tab switch), included by ui_map_test.cpp. The game's HUD menu is faked as the
// mids kiln.hooks would call in one UI frame: the menu's tab read (rcx = the tab), the map menu's draw when the tab is
// the map's, the menu's close decision (bl), then GameUiFrame's insertion point; the screen stack is kiln.ui's screen
// (the HUD screen byte) and kiln.types' HudScreenType values; the mouse is GetAsyncKeyState's.

namespace ctl {
// the game's HUD screen values (kiln.types by name, as on 26430625: InGame 1, InGameMenu 4, Map 5) and a chest's
constexpr uint8_t kInGame = 1, kMenu = 4, kMap = 5, kChest = 22;
// the menu's tab numbers (sigdb captures of the tab keys, as on all three measured clients)
constexpr uint64_t kTabMap = 1, kTabJournal = 2, kTabCrafting = 3, kTabInventory = 4, kTabCharacter = 5, kTabSkills = 6;

uint32_t ui_thread = 77, this_thread = 77;
std::set<uint32_t> held;  // virtual keys down
struct Toggle {
    uintptr_t fn, ctx;
    uint8_t type;
};
std::vector<Toggle> toggles;
bool toggle_faults = false;
std::map<std::string, int64_t> huds = {{"InGame", kInGame}, {"InGameMenu", kMenu}, {"Map", kMap}};
std::set<std::string> unqualified;
uintptr_t ui_app_ctx = 0x5150;  // what the UiApp global holds while a frame runs
uintptr_t ui_app = 0;           // the global itself (its address is the symbol)

struct Ended {
    KilnMapResult r;
    void* user;
};
std::vector<Ended> ended;
void KILN_CALL on_done(const KilnMapResult* r, void* user) { ended.push_back({*r, user}); }

void install() {
    Env& e = env();
    e.thread_id = [] { return this_thread; };
    e.key_down = [](uint32_t vk) { return held.count(vk) != 0; };
    e.write = [](uintptr_t dst, const void* src, size_t n) {
        if (!dst) return false;
        std::memcpy(reinterpret_cast<void*>(dst), src, n);
        return true;
    };
    e.qualified = [](const char* f, std::string* why) {
        if (unqualified.count(f)) {
            if (why) *why = std::string(f) + " is measured on game builds 26430625, 27054636, 27063612 only";
            return false;
        }
        return true;
    };
    e.hud_value = [](const char* name) -> int64_t {
        const auto it = huds.find(name);
        return it == huds.end() ? -1 : it->second;
    };
    e.call_map_toggle = [](uintptr_t fn, uintptr_t ctx, uint8_t type) {
        if (toggle_faults) return false;
        toggles.push_back({fn, ctx, type});
        return true;
    };
    e.call_map_done = [](KilnMapDoneFn fn, const KilnMapResult* r, void* user) {
        fn(r, user);
        return true;
    };
}

// the measured clients: kiln.map v1's names plus the control's sites, tabs and features
void measured() {
    fake::measured();
    fake::rows.insert({"map.close", "map.tabs", "map.open"});
    fake::symbols["ui/HudMenuCloseTest"] = 0x4000;
    fake::symbols["ui/HudMenuTabRead"] = 0x5000;
    fake::symbols["ui/ConfirmFrameInsert"] = 0x6000;
    fake::symbols["ui/ConfirmUiApp"] = reinterpret_cast<uintptr_t>(&ui_app);
    fake::symbols["ui/EntityScreenToggle"] = 0x7000;
    fake::constants["map/menu.tab_last"] = 6;
    fake::constants["map/tab.none"] = 7;
    fake::constants["map/tab.map"] = kTabMap;
    fake::constants["map/tab.journal"] = kTabJournal;
    fake::constants["map/tab.crafting"] = kTabCrafting;
    fake::constants["map/tab.inventory"] = kTabInventory;
    fake::constants["map/tab.character"] = kTabCharacter;
    fake::constants["map/tab.skills"] = kTabSkills;
    unqualified.clear();
}

KilnMidFn mid_at(uintptr_t target) {
    for (auto& m : fake::mids)
        if (m.target == target) return m.fn;
    return nullptr;
}

// The game's UI in one frame. hud: the HUD screen byte (kiln.ui's screen of this frame); menu: the tabbed menu draws
// (tab is its tab: the map draws when it is the map's); bl: the menu's own close decision; insertion: GameUiFrame's
// insertion point runs (UiApp published).
struct Ui {
    uint8_t hud = kInGame;
    bool menu = false;
    uint64_t tab = kTabInventory;
    bool bl = false;
    bool decision = true;  // the menu reaches its close decision this frame
    uint64_t rbx_after = 0;
    bool insertion = true;
};
Ui g_ui;
uint64_t g_frame = 100;

void inner(void*, void*) {
    ++fake::frame_calls;
    if (g_ui.menu) {
        if (KilnMidFn m = mid_at(0x5000)) {
            KilnRegisters r{};
            r.rcx = reinterpret_cast<uintptr_t>(&g_ui.tab);
            m(&r, nullptr);
        }
        if (g_ui.tab == kTabMap) {
            if (KilnMidFn m = clip_mid()) {
                KilnRegisters r{};
                r.rsp = reinterpret_cast<uintptr_t>(g_game->stack);
                m(&r, nullptr);
            }
            if (DrawHook d = draw_hook()) d(g_game->scope_scaled, g_game->view);
        }
        if (g_ui.decision)
            if (KilnMidFn m = mid_at(0x4000)) {
                KilnRegisters r{};
                r.rbx = 0x1234500 | (g_ui.bl ? 1 : 0);
                m(&r, nullptr);
                g_ui.rbx_after = r.rbx;
            }
    }
    if (g_ui.insertion)
        if (KilnMidFn m = mid_at(0x6000)) {
            ui_app = ui_app_ctx;
            KilnRegisters r{};
            m(&r, nullptr);
            ui_app = 0;
        }
}

void frame(FakeGame& g) {
    g_game = &g;
    fake::screen.frame = ++g_frame;
    fake::screen.hud_screen = g_ui.hud;
    fake::screen.ui_thread = ui_thread;
    for (auto& r : fake::raws)
        if (r.target == 0x1000) *r.original = reinterpret_cast<void*>(&inner);
    frame_hook()(g.sys10(), nullptr);
}

KilnMapState state_now(KilnResult* rc = nullptr) {
    KilnMapState s{};
    s.size = sizeof s;
    const KilnResult r = map_table()->state(&s);
    if (rc) *rc = r;
    return s;
}

KilnResult ask(uint32_t op, uint64_t* id, uint64_t generation = 0, uint32_t screen = 0, uint32_t tab = 0,
               uint64_t session = 0, KilnOwner owner = 9, void* user = nullptr) {
    KilnMapRequest q{};
    q.size = sizeof q;
    q.op = op;
    q.generation = generation;
    q.session = session;
    q.screen = screen;
    q.tab = tab;
    q.zoom_step = -1;
    return map_table()->request(owner, &q, &on_done, user, id);
}

// the first use (planned, nothing hooked) and kiln.ui's next post-frame UI tick (the hooks go in)
void ready() {
    state_now();
    fake::tick();
}

void reset() {
    measured();
    map_reset_for_tests();
    fake::raws.clear();
    fake::mids.clear();
    fake::client = ClientNow{7, 3, 100};
    fake::screen = KilnUiScreen{};
    fake::screen.size = sizeof fake::screen;
    fake::screen.ui_state = KILN_UI_STATE_PLAY;
    fake::screen.ui_thread = ui_thread;
    this_thread = ui_thread;
    held.clear();
    toggles.clear();
    toggle_faults = false;
    ended.clear();
    g_ui = Ui{};
    fake::ticks = 50000;
    fake::hooks_outside_tick = 0;
    fake::tick_available = true;
}

// ---- the tests ----

void abi_and_availability() {
    reset();
    const KilnMapApi* t = map_table();
    CHECK(t->header.version == 2 && t->header.size >= offsetof(KilnMapApi, request) + sizeof(void*) && t->state &&
              t->request,
          "the table is v2 with state and request at its tail");
    CHECK(t->state(nullptr) == KILN_ERR_INVALID_ARGUMENT, "state(null) is an invalid argument");
    KilnResult rc;
    KilnMapState s = state_now(&rc);
    fake::tick();
    s = state_now(&rc);
    const uint32_t want = (1u << KILN_MAP_OP_CLOSE) | (1u << KILN_MAP_OP_OPEN) | (1u << KILN_MAP_OP_SWITCH_TAB);
    CHECK(rc == KILN_OK && s.ops == want && s.flags == 0 && s.generation == 0,
          "measured: close, open and switch-tab available (not centre), nothing shown yet");
    CHECK(std::string(s.reason).find("centre") != std::string::npos, "the reason says the centre is not mapped: %s",
          s.reason);
    CHECK(mid_at(0x4000) && mid_at(0x5000) && mid_at(0x6000), "the close decision, tab read and insertion mids are in");

    uint64_t id = 5;
    CHECK(ask(KILN_MAP_OP_CENTER, &id) == KILN_ERR_UNAVAILABLE && id == 0, "CENTER: unavailable on every build");

    reset();
    unqualified.insert("map.close");
    ready();
    s = state_now(&rc);
    CHECK(rc == KILN_OK && !(s.ops & (1u << KILN_MAP_OP_CLOSE)) && (s.ops & (1u << KILN_MAP_OP_OPEN)) &&
              std::string(s.reason).find("map.close") != std::string::npos,
          "an unqualified build: close off with its reason, the others on (%s)", s.reason);
    CHECK(!mid_at(0x4000) && mid_at(0x5000), "and its mid is not put in");
    CHECK(ask(KILN_MAP_OP_CLOSE, &id) == KILN_ERR_UNAVAILABLE, "CLOSE refuses there");

    reset();
    huds.erase("InGameMenu");
    ready();
    s = state_now(&rc);
    CHECK(!(s.ops & (1u << KILN_MAP_OP_OPEN)) && std::string(s.reason).find("InGameMenu") != std::string::npos,
          "a HUD screen name kiln.types lacks: open off with its reason");
    huds["InGameMenu"] = kMenu;

    reset();
    fake::constants.erase("map/tab.journal");
    ready();
    s = state_now(&rc);
    CHECK(!(s.ops & (1u << KILN_MAP_OP_SWITCH_TAB)) && (s.ops & (1u << KILN_MAP_OP_CLOSE)),
          "a missing tab capture: switch-tab off, close stays");

    reset();
    fake::client_side = false;
    s = state_now(&rc);
    CHECK(rc == KILN_ERR_UNAVAILABLE && ask(KILN_MAP_OP_CLOSE, &id) == KILN_ERR_UNAVAILABLE,
          "a dedicated server: state and request unavailable");
    fake::client_side = true;
}

void arguments_and_threads() {
    reset();
    ready();
    uint64_t id = 5;
    CHECK(ask(KILN_MAP_OP_CLOSE, &id, 0, 0, 0, 0, 0) == KILN_ERR_INVALID_ARGUMENT && id == 0, "owner 0: invalid");
    CHECK(ask(9, &id) == KILN_ERR_INVALID_ARGUMENT, "an unknown op: invalid");
    CHECK(ask(KILN_MAP_OP_OPEN, &id, 0, 7) == KILN_ERR_INVALID_ARGUMENT, "OPEN with an unknown screen: invalid");
    CHECK(ask(KILN_MAP_OP_SWITCH_TAB, &id, 0, 0, 0) == KILN_ERR_INVALID_ARGUMENT, "SWITCH_TAB to no tab: invalid");
    CHECK(ask(KILN_MAP_OP_SWITCH_TAB, &id, 0, 0, KILN_MAP_TAB_SOCIAL) == KILN_ERR_UNAVAILABLE,
          "SWITCH_TAB to Social: unavailable (its gate is not mapped)");
    this_thread = 5;
    CHECK(ask(KILN_MAP_OP_CLOSE, &id) == KILN_ERR_WRONG_THREAD && id == 0, "another thread than the UI's: wrong thread");
    this_thread = ui_thread;
    fake::screen.ui_thread = 0;
    CHECK(ask(KILN_MAP_OP_CLOSE, &id) == KILN_ERR_WRONG_THREAD, "no UI frame seen yet: wrong thread");
    fake::screen.ui_thread = ui_thread;
    uint64_t ids[KILN_MAP_REQUESTS] = {};
    bool all = true;
    for (uint32_t i = 0; i < KILN_MAP_REQUESTS; ++i) all = all && ask(KILN_MAP_OP_CLOSE, &ids[i]) == KILN_OK && ids[i];
    CHECK(all && ask(KILN_MAP_OP_CLOSE, &id) == KILN_ERR_BUFFER_TOO_SMALL && id == 0,
          "%u open requests: the next is refused", KILN_MAP_REQUESTS);
    CHECK(state_now().pending == KILN_MAP_REQUESTS, "state counts them");
    map_owner_retired(9);
    FakeGame g;
    frame(g);
    CHECK(ended.empty() && state_now().pending == 0, "a retired owner's requests go without a call");
}

void state_and_generations() {
    reset();
    ready();
    FakeGame g;
    g_ui.hud = kInGame;
    frame(g);
    KilnMapState s = state_now();
    CHECK(s.flags == KILN_MAP_STATE_IN_GAME && s.screen == KILN_MAP_SCREEN_NONE && s.tab == KILN_MAP_TAB_NONE &&
              s.session == 3 && s.frame == g_frame,
          "in game, nothing open: flags IN_GAME only");
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    s = state_now();
    const uint64_t g1 = s.generation;
    CHECK((s.flags & KILN_MAP_STATE_OPEN) && (s.flags & KILN_MAP_STATE_MENU) && s.screen == KILN_MAP_SCREEN_STANDALONE &&
              s.tab == KILN_MAP_TAB_MAP && g1 != 0,
          "the map key's map: open, standalone, tab Map, a generation");
    frame(g);
    CHECK(state_now().generation == g1, "the same map next frame: the same generation");
    g_ui.tab = kTabJournal;
    frame(g);
    s = state_now();
    CHECK(!(s.flags & KILN_MAP_STATE_OPEN) && s.tab == KILN_MAP_TAB_JOURNAL && s.generation == g1,
          "switched to the Journal tab: not open, tab Journal, the same menu");
    g_ui.tab = kTabMap;
    frame(g);
    s = state_now();
    CHECK((s.flags & KILN_MAP_STATE_OPEN) && s.generation != g1, "back on the map: a new generation (another showing)");
    g_ui.hud = kMenu;
    frame(g);
    const uint64_t g2 = state_now().generation;
    CHECK(state_now().screen == KILN_MAP_SCREEN_MENU_TAB && g2 != s.generation,
          "the HUD screen became the in-game menu: the menu tab, a new generation");
    g_ui.tab = 0;  // the Social tab: the tab number no captured key uses within 0..tab_last
    frame(g);
    CHECK(state_now().tab == KILN_MAP_TAB_SOCIAL, "tab 0 (no tab key captures it, within 0..6) reads as Social");
    fake::client.session = 4;
    frame(g);
    CHECK(state_now().generation != g2 && state_now().session == 4, "another client session: a new generation");
}

void close_normal() {
    reset();
    ready();
    FakeGame g;
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    const uint64_t gen = state_now().generation;
    uint64_t id = 0;
    CHECK(ask(KILN_MAP_OP_CLOSE, &id, gen, 0, 0, 3, 9, &g) == KILN_OK && id != 0, "CLOSE of this screen: asked");
    CHECK(ended.empty(), "nothing ends before a UI frame");
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 1 && (g_ui.rbx_after & ~0xffull) == 0x1234500,
          "the menu's close decision is set (bl = 1), the rest of rbx kept");
    CHECK(ended.size() == 1 && ended[0].r.id == id && ended[0].r.status == KILN_MAP_DONE &&
              ended[0].r.op == KILN_MAP_OP_CLOSE && ended[0].user == &g && ended[0].r.frame == g_frame,
          "done once after the frame: DONE (%s)", ended.empty() ? "" : ended[0].r.reason);
    KilnMapState s = state_now();
    CHECK((s.flags & KILN_MAP_STATE_CLOSING) && (s.flags & KILN_MAP_STATE_KILN_CLOSING) && s.pending == 0,
          "the state says closing, Kiln's close (presses are kept from the game)");
    // the game's fade: the menu still draws and reaches its decision; Kiln answers nothing more
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 0, "next frame: the decision is the game's again (bl 0)");
    CHECK(state_now().flags & KILN_MAP_STATE_KILN_CLOSING, "still Kiln's close while the menu fades");
    // the fade is done: the menu stops drawing; the toggle lands a frame later
    g_ui.menu = false;
    frame(g);
    CHECK(state_now().flags & KILN_MAP_STATE_KILN_CLOSING, "the menu gone but the HUD not yet InGame: still closing");
    g_ui.hud = kInGame;
    frame(g);
    s = state_now();
    CHECK(s.flags == KILN_MAP_STATE_IN_GAME, "back in game: closing ends");
}

// Kiln's close keeps presses from the game only until the game left the menu's HUD screen: also when it returns to
// another screen than InGame (the screen the menu was opened over), and where kiln.types does not name InGame.
void close_returns_to_another_screen() {
    FakeGame g;
    uint64_t id = 0;
    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id);
    frame(g);
    CHECK(state_now().flags & KILN_MAP_STATE_KILN_CLOSING, "(set up: Kiln's close runs)");
    g_ui.menu = false;  // the fade is done; the toggle lands a frame later
    frame(g);
    CHECK(state_now().flags & KILN_MAP_STATE_KILN_CLOSING, "the menu gone, its HUD screen still up: presses still kept");
    g_ui.hud = kChest;  // the game returns to the screen the map was opened over
    frame(g);
    CHECK(!(state_now().flags & KILN_MAP_STATE_KILN_CLOSING),
          "the game returned to another screen than InGame: presses go to it again at once");

    reset();
    huds.erase("InGame");
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id);
    frame(g);
    g_ui.menu = false;
    frame(g);
    g_ui.hud = kInGame;
    frame(g);
    CHECK(!(state_now().flags & KILN_MAP_STATE_KILN_CLOSING),
          "kiln.types without InGame: the close still ends when the game leaves the menu's HUD screen");
    huds["InGame"] = kInGame;

    // no UI frame comes any more (the frame link off after a fault, the game stalled): presses are not kept for ever
    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id);
    frame(g);
    CHECK(state_now().flags & KILN_MAP_STATE_KILN_CLOSING, "(set up: Kiln's close runs)");
    fake::ticks += 1000;
    CHECK(state_now().flags & KILN_MAP_STATE_KILN_CLOSING, "a UI frame 1 s ago: still Kiln's close");
    fake::ticks += 1001;
    CHECK(!(state_now().flags & KILN_MAP_STATE_KILN_CLOSING) && (state_now().flags & KILN_MAP_STATE_CLOSING),
          "no UI frame for over 2 s: presses are no longer kept (the rest of the state stays as it was)");
}

void close_waits_for_the_mouse() {
    reset();
    ready();
    FakeGame g;
    g_ui = Ui{kMenu, true, kTabMap};
    frame(g);
    uint64_t id = 0;
    held = {0x01};
    CHECK(ask(KILN_MAP_OP_CLOSE, &id) == KILN_OK, "CLOSE while the left button is held");
    frame(g);
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 0 && ended.empty() && state_now().pending == 1,
          "held: the decision is not set, the request waits");
    for (uint32_t i = 0; i < 2 * KILN_MAP_FRAMES; ++i) frame(g);  // held for many frames, less than the wait's time
    CHECK(ended.empty(), "a press held over %u frames (within the time): still waiting, not NOT_SEEN", 2 * KILN_MAP_FRAMES);
    held.clear();
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 1 && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE,
          "released: closed in the next frame");

    reset();
    ready();
    g_ui = Ui{kMenu, true, kTabMap};
    frame(g);
    held = {0x05};
    ask(KILN_MAP_OP_CLOSE, &id);
    frame(g);
    fake::ticks += KILN_MAP_INPUT_WAIT_MS + 1;
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 0 && ended.size() == 1 && ended[0].r.status == KILN_MAP_REFUSED &&
              ended[0].r.why == KILN_MAP_WHY_INPUT_HELD,
          "a side button held past the wait: refused INPUT_HELD, nothing closed");
    CHECK(!(state_now().flags & KILN_MAP_STATE_CLOSING), "and the map is not closing");
}

void close_refusals() {
    FakeGame g;
    uint64_t id = 0;
    // stale screen: the map closed and opened again before Kiln acts
    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    const uint64_t old = state_now().generation;
    g_ui.tab = kTabJournal;
    frame(g);
    g_ui.tab = kTabMap;
    frame(g);
    CHECK(state_now().generation != old, "(set up: another showing)");
    ask(KILN_MAP_OP_CLOSE, &id, old);
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 0 && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_STALE_SCREEN,
          "a handle of an earlier showing: refused STALE_SCREEN, nothing closed");
    // stale session
    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id, 0, 0, 0, 2);
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 0 && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_STALE_SESSION,
          "another session: refused STALE_SESSION");
    // not open
    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id);
    frame(g);
    CHECK(ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_NOT_OPEN, "the map not shown: refused NOT_OPEN");
    // the menu on another tab: the map does not show
    reset();
    ready();
    g_ui = Ui{kMenu, true, kTabInventory};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id);
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 0 && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_NOT_OPEN,
          "the menu on the Inventory tab: refused NOT_OPEN, the menu stays");
    // the game closes it in the same frame (the player's Escape): done, Kiln sets nothing
    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    ask(KILN_MAP_OP_CLOSE, &id);
    g_ui.bl = true;
    frame(g);
    CHECK((g_ui.rbx_after & 0xff) == 1 && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE &&
              (state_now().flags & KILN_MAP_STATE_CLOSING) && !(state_now().flags & KILN_MAP_STATE_KILN_CLOSING),
          "the game's own close in that frame: DONE, closing but not Kiln's");
    // the decision never reached: NOT_SEEN after KILN_MAP_FRAMES
    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    g_ui.decision = false;
    ask(KILN_MAP_OP_CLOSE, &id);
    for (uint32_t i = 0; i <= KILN_MAP_FRAMES; ++i) frame(g);
    CHECK(ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_NOT_SEEN, "the decision never reached: NOT_SEEN");
}

void switch_tabs() {
    FakeGame g;
    uint64_t id = 0;
    reset();
    ready();
    g_ui = Ui{kMenu, true, kTabInventory};
    frame(g);
    ask(KILN_MAP_OP_SWITCH_TAB, &id, state_now().generation, 0, KILN_MAP_TAB_MAP);
    frame(g);
    CHECK(g_ui.tab == kTabMap && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE,
          "SWITCH_TAB to Map: the tab byte is the map's before the game reads it, DONE");
    KilnMapState s = state_now();
    CHECK((s.flags & KILN_MAP_STATE_OPEN) && s.tab == KILN_MAP_TAB_MAP && s.screen == KILN_MAP_SCREEN_MENU_TAB,
          "and the map drew in that frame");
    ended.clear();
    ask(KILN_MAP_OP_SWITCH_TAB, &id, 0, 0, KILN_MAP_TAB_SKILLS);
    frame(g);
    CHECK(g_ui.tab == kTabSkills && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE, "to Skills");
    ended.clear();
    ask(KILN_MAP_OP_SWITCH_TAB, &id, 0, 0, KILN_MAP_TAB_SKILLS);
    frame(g);
    CHECK(ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE, "to the tab already shown: DONE");
    // refusals: no menu, a closing menu, a stale menu
    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    ask(KILN_MAP_OP_SWITCH_TAB, &id, 0, 0, KILN_MAP_TAB_MAP);
    frame(g);
    CHECK(ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_NOT_OPEN, "no menu: NOT_OPEN");
    reset();
    ready();
    g_ui = Ui{kMenu, true, kTabMap, true};  // the player's Escape this frame
    frame(g);
    g_ui.bl = false;
    ask(KILN_MAP_OP_SWITCH_TAB, &id, 0, 0, KILN_MAP_TAB_JOURNAL);
    frame(g);
    CHECK(g_ui.tab == kTabMap && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_CLOSING,
          "a closing menu: CLOSING, the tab untouched");
    reset();
    ready();
    g_ui = Ui{kMenu, true, kTabInventory};
    frame(g);
    const uint64_t old = state_now().generation;
    g_ui.hud = kInGame;
    g_ui.menu = false;
    frame(g);
    g_ui.hud = kMenu;
    g_ui.menu = true;
    frame(g);
    ask(KILN_MAP_OP_SWITCH_TAB, &id, old, 0, KILN_MAP_TAB_MAP);
    frame(g);
    CHECK(g_ui.tab == kTabInventory && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_STALE_SCREEN,
          "the menu closed and opened again: STALE_SCREEN, the tab untouched");
}

void open_map() {
    FakeGame g;
    uint64_t id = 0;
    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    CHECK(ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE) == KILN_OK, "OPEN standalone from the game's HUD");
    frame(g);
    CHECK(toggles.size() == 1 && toggles[0].fn == 0x7000 && toggles[0].ctx == ui_app_ctx && toggles[0].type == kMap,
          "toggleHudScreen(UiApp, Map) at the insertion point");
    CHECK(ended.empty(), "not done before the map shows");
    frame(g);  // the queued command lands
    CHECK(toggles.size() == 1, "asked once");
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    CHECK(ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE && ended[0].r.op == KILN_MAP_OP_OPEN,
          "the map shows: DONE");

    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_MENU_TAB);
    frame(g);
    CHECK(toggles.size() == 1 && toggles[0].type == kMenu, "OPEN as the menu tab: toggleHudScreen(UiApp, InGameMenu)");
    g_ui = Ui{kMenu, true, kTabCrafting};  // the menu opens on its last tab
    frame(g);
    CHECK(g_ui.tab == kTabMap && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE,
          "its first frame switches to the map tab: DONE");

    reset();
    ready();
    g_ui = Ui{kMenu, true, kTabJournal};
    frame(g);
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE);
    frame(g);
    frame(g);
    CHECK(toggles.empty() && g_ui.tab == kTabMap && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE,
          "the menu up on another tab: OPEN switches it to the map, no toggle");

    reset();
    ready();
    g_ui = Ui{kMap, true, kTabMap};
    frame(g);
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE);
    frame(g);
    CHECK(toggles.empty() && ended.size() == 1 && ended[0].r.status == KILN_MAP_DONE, "already open: DONE, nothing asked");

    reset();
    ready();
    g_ui = Ui{kChest};
    frame(g);
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE);
    frame(g);
    CHECK(toggles.empty() && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_BUSY, "a chest open: BUSY");

    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    fake::screen.ui_state = 2;  // the main menu
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE);
    frame(g);
    CHECK(toggles.empty() && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_NOT_IN_GAME, "no world's HUD: NOT_IN_GAME");

    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE);
    for (uint32_t i = 0; i <= KILN_MAP_FRAMES + 1; ++i) frame(g);
    CHECK(toggles.size() == 1 && ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_NOT_SEEN,
          "the game never showed it: NOT_SEEN");

    reset();
    ready();
    g_ui = Ui{kInGame};
    frame(g);
    toggle_faults = true;
    ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE);
    frame(g);
    CHECK(ended.size() == 1 && ended[0].r.why == KILN_MAP_WHY_UNAVAILABLE &&
              !(state_now().ops & (1u << KILN_MAP_OP_OPEN)),
          "a fault in toggleHudScreen: UNAVAILABLE, open off for the session");
}

// The map-178 review: the control's mids (GameUiFrame's insertion point among them) go in on kiln.ui's post-frame UI
// tick, never on the thread that first touches kiln.map; requests made while they wait are taken and acted on after.
void hooks_on_the_ui_tick() {
    FakeGame g;
    uint64_t id = 0;
    reset();
    this_thread = 5;  // a worker thread touches kiln.map first
    KilnResult rc;
    KilnMapState s = state_now(&rc);
    const uint32_t want = (1u << KILN_MAP_OP_CLOSE) | (1u << KILN_MAP_OP_OPEN) | (1u << KILN_MAP_OP_SWITCH_TAB);
    CHECK(rc == KILN_OK && (s.ops & want) == want && fake::raws.empty() && fake::mids.empty(),
          "the first state() on another thread: the planned operations, nothing hooked");
    this_thread = ui_thread;
    g_ui = Ui{kInGame};
    CHECK(ask(KILN_MAP_OP_OPEN, &id, 0, KILN_MAP_SCREEN_STANDALONE) == KILN_OK && id,
          "OPEN while the hooks wait for the tick: taken");
    fake::tick();
    CHECK(mid_at(0x4000) && mid_at(0x5000) && mid_at(0x6000) && fake::hooks_outside_tick == 0,
          "the tick (GameUiFrame has returned) puts the close, tab and insertion mids in, nothing outside it");
    frame(g);
    CHECK(toggles.size() == 1 && toggles[0].type == kMap, "the request made before is acted on in the next frame");

    reset();
    fake::hook_result = KILN_ERR_UNAVAILABLE;
    state_now();
    g_ui = Ui{kInGame};
    ask(KILN_MAP_OP_CLOSE, &id, 0, 0, 0, 0, 9, &g);
    CHECK(ended.empty(), "(set up: a CLOSE waits for the install)");
    fake::tick();
    fake::hook_result = KILN_OK;
    CHECK(ended.size() == 1 && ended[0].r.status == KILN_MAP_REFUSED && ended[0].r.why == KILN_MAP_WHY_UNAVAILABLE &&
              ended[0].user == &g,
          "an install refused at the tick: the waiting request ends UNAVAILABLE there (%s)",
          ended.empty() ? "" : ended[0].r.reason);
    CHECK(state_now(&rc).ops == 0 && rc == KILN_ERR_UNAVAILABLE && ask(KILN_MAP_OP_CLOSE, &id) == KILN_ERR_UNAVAILABLE,
          "and kiln.map is unavailable from then on");
}

void run() {
    install();
    abi_and_availability();
    arguments_and_threads();
    state_and_generations();
    close_normal();
    close_returns_to_another_screen();
    close_waits_for_the_mouse();
    close_refusals();
    switch_tabs();
    open_map();
    hooks_on_the_ui_tick();
}
}  // namespace ctl
