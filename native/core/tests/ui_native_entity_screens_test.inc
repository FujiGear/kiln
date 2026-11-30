// SPDX-License-Identifier: MIT
// kiln.ui.entityscreens (ui_native_entity_screens.cpp) on fakes (EMBER #14d): the play data is a byte array, the game's
// player-UI update is the mid hook at its merge point followed by what the update does after it on client 26430625
// (the play data's entity id, the workshop read from the target's crafting interaction, the target kept while it exists
// and the HUD is not InGame), the UI frame is the HUD dispatcher's crafting cases (no target or no workshop: back to the
// HUD) followed by kiln.ui's (fake) post-frame UI tick, the screen setter is a fake that writes the HUD screen byte.
// Local player only; the stale workshop cleared before the target is bound; OPENED only with the requested screen,
// target and a workshop; NOT_OPENED for a missing entity, no workshop, another screen or target, a hidden HUD, a world
// change, no update; the bounded waits; one request at a time in order and the 16-request bound; cancel; owner
// revocation; a fault of the setter or a write turning it off; exactly one done() per request, outside the update. As
// kiln.ui.confirm after its review (d1a246f5): the hook goes in on the post-frame UI tick, never on the caller's thread
// (a refused install ends queued requests UNAVAILABLE); an update racing the install is harmless; the merge point is
// not re-entered and its thread flag survives an exception; a fault stays off under a concurrent status.
namespace estest {

constexpr const char* kMeasured = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77";
constexpr const char* kRow = "ui.entity_screens";
constexpr const char* kMergeLabel = "ui.entity_screens/PlayerUiMerge";
constexpr uint32_t kTargetAt = 0x2c50, kWorkshopAt = 0x2e48, kHudAt = 0x1cd8, kEntityAt = 0x18;
constexpr uint8_t kInGame = 1, kStation = 25, kNpc = 27, kNoUi = 51;
constexpr uint32_t kLocal = 77, kOther = 901;
constexpr uint32_t kNpcWorkshop = 0x4da88f73, kStationWorkshop = 0x11;
constexpr uint32_t NPC = KILN_UI_ENTITY_SCREEN_NPC_CRAFTING, STATION = KILN_UI_ENTITY_SCREEN_STATION_CRAFTING;

alignas(16) uint8_t merge_code[16], setter_code[16];  // the hook site's and the setter's stand-ins
alignas(16) uint8_t play_mem[0x3000], other_mem[0x3000];  // the local player's play data, another entity's
std::string image_sha;
std::set<std::string> open;
bool ticks_ok = true;
int tick_subscriptions = 0;
void (*tick_fn)(uint64_t, void*) = nullptr;
void* tick_user = nullptr;
uint64_t ui_frames = 0;
bool setter_faults = false, in_mid = false, regs_kept = true;
uintptr_t write_fault_at = 0;  // a write there faults
struct SetterCall {
    uintptr_t play;
    uint8_t screen;
};
std::vector<SetterCall> setter_calls;
struct Write {
    uintptr_t at;  // offset in play_mem, or the address when outside it
    uint32_t value;
};
std::vector<Write> writes;
std::map<uint32_t, uint32_t> world;  // the client world's entities: id -> the workshop of its crafting interaction (0: none)
bool (*write_before)(uintptr_t, const void*, size_t) = nullptr;

struct Got {
    KilnUiEntityScreenResult r;
    std::string reason;
    bool in_mid;
    void* user;
};
std::vector<Got> got;
std::function<void(const KilnUiEntityScreenResult*)> on_got;  // extra work inside the next done()

uint32_t get32(const uint8_t* p, uint32_t at) {
    uint32_t v;
    std::memcpy(&v, p + at, 4);
    return v;
}
void put32(uint8_t* p, uint32_t at, uint32_t v) { std::memcpy(p + at, &v, 4); }

// One player-UI update of play data `p`: the merge point (Kiln's mid hook), then what the game's update does after it.
void update(uint8_t* p = play_mem, uint32_t entity = kLocal) {
    KilnRegisters r{};
    r.rip = 0xF00D;
    r.rsi = addr(p);
    r.rcx = 0x1234;
    r.rax = 0x55;
    const KilnRegisters before = r;
    if (KilnMidFn m = mid_at(kMergeLabel)) {
        in_mid = true;
        m(&r, nullptr);
        in_mid = false;
    }
    regs_kept &= std::memcmp(&r, &before, sizeof r) == 0;
    put32(p, kEntityAt, entity);  // play + 0x18: the update's entity
    const uint32_t t = get32(p, kTargetAt);
    if (t) {  // the target's crafting interaction: its workshop id
        const auto it = world.find(t);
        if (it != world.end() && it->second) put32(p, kWorkshopAt, it->second);
    }
    if (p[kHudAt] == kInGame || (t && !world.count(t))) put32(p, kTargetAt, 0);  // the target kept while it matters
}
void tick() {
    if (tick_fn) tick_fn(++ui_frames, tick_user);
}
// One UI frame: the HUD dispatcher's crafting cases (no target or no workshop: back to the HUD), then the UI tick.
void ui_frame() {
    uint8_t& hud = play_mem[kHudAt];
    if ((hud == kNpc || hud == kStation) && (!get32(play_mem, kTargetAt) || !get32(play_mem, kWorkshopAt))) hud = kInGame;
    tick();
}
void step() {  // a game frame: the client world's update, then the UI frame
    update();
    ui_frame();
}

void KILN_CALL on_done(const KilnUiEntityScreenResult* r, void* user) {
    got.push_back({*r, r->reason, in_mid, user});
    if (on_got) {
        auto f = std::move(on_got);
        on_got = nullptr;
        f(r);
    }
}
void KILN_CALL throwing_done(const KilnUiEntityScreenResult* r, void* user) {
    on_done(r, user);
    throw std::runtime_error("a mod's done callback bug");
}

const KilnUiEntityScreensApi* T() { return entity_screens_table(); }

KilnResult ask_rc(KilnOwner o, uint32_t target, uint32_t screen, uint64_t* id, void* user = nullptr,
                  KilnUiEntityScreenDoneFn fn = &on_done) {
    return T()->request(o, target, screen, fn, user, id);
}
uint64_t ask(KilnOwner o, uint32_t target, uint32_t screen = NPC, void* user = nullptr) {
    uint64_t id = 0;
    return ask_rc(o, target, screen, &id, user) == KILN_OK ? id : 0;
}
KilnUiEntityScreenStatus status_now() {
    KilnUiEntityScreenStatus s{};
    s.size = sizeof s;
    T()->status(&s);
    return s;
}
const Got* result_of(uint64_t id) {
    const Got* found = nullptr;
    for (const auto& g : got)
        if (g.r.id == id) found = &g;
    return found;
}
size_t results_of(uint64_t id) {
    size_t n = 0;
    for (const auto& g : got) n += g.r.id == id;
    return n;
}
bool ended(uint64_t id, uint32_t status, uint32_t why = KILN_UI_ENTITY_SCREEN_WHY_NONE) {
    const Got* g = result_of(id);
    return g && results_of(id) == 1 && g->r.status == status && g->r.why == why && g->r.size == sizeof g->r;
}

void setup() {
    fake::reset();
    entity_screens_reset_for_tests();
    std::memset(merge_code, 0x90, sizeof merge_code);
    std::memset(setter_code, 0xCC, sizeof setter_code);
    std::memset(play_mem, 0, sizeof play_mem);
    std::memset(other_mem, 0, sizeof other_mem);
    play_mem[kHudAt] = kInGame;
    put32(play_mem, kEntityAt, kLocal);  // after its first update
    other_mem[kHudAt] = kInGame;
    put32(other_mem, kEntityAt, kOther);
    world = {{500, kNpcWorkshop}, {600, kStationWorkshop}, {700, 0}, {kLocal, 0}, {kOther, 0}};
    fake::client = ClientNow{kLocal, 3, 9000};
    fake::symbols = {{"ui/EntityScreenMerge", addr(merge_code)}, {"ui/EntityScreenSetter", addr(setter_code)}};
    fake::constants = {{"ui/entity_screens.target", kTargetAt}, {"ui/entity_screens.workshop", kWorkshopAt},
                       {"ui/entity_screens.hud", kHudAt}, {"ui/entity_screens.entity", kEntityAt}};
    fake::rows.insert(kRow);
    open = {kRow};
    image_sha = kMeasured;
    ticks_ok = true;
    tick_subscriptions = 0;
    tick_fn = nullptr;
    tick_user = nullptr;
    setter_faults = in_mid = false;
    regs_kept = true;
    write_fault_at = 0;
    setter_calls.clear();
    writes.clear();
    got.clear();
    on_got = nullptr;
    Env& e = env();
    if (!write_before) write_before = e.write;
    e.feature_open = [](const char* n) { return open.count(n) != 0; };
    e.image_is = [](const char* sha) { return sha && image_sha == sha; };
    e.subscribe_ui_tick = [](void (*fn)(uint64_t, void*), void* user) {
        ++tick_subscriptions;
        if (!ticks_ok) return false;
        tick_fn = fn;
        tick_user = user;
        return true;
    };
    e.call_screen_setter = [](uintptr_t fn, uintptr_t play, uint8_t screen) {
        setter_calls.push_back({play, screen});
        if (fn != addr(setter_code) || setter_faults) return false;
        reinterpret_cast<uint8_t*>(play)[kHudAt] = screen;
        return true;
    };
    e.call_entity_screen_done = [](KilnUiEntityScreenDoneFn fn, const KilnUiEntityScreenResult* r, void* user) {
        try {
            fn(r, user);
            return true;
        } catch (...) {
            return false;
        }
    };
    e.write = [](uintptr_t dst, const void* src, size_t n) {
        uint32_t v = 0;
        std::memcpy(&v, src, std::min<size_t>(n, 4));
        const bool in_play = dst >= addr(play_mem) && dst < addr(play_mem) + sizeof play_mem;
        writes.push_back({in_play ? dst - addr(play_mem) : dst, v});
        if (!dst || dst == write_fault_at) return false;
        std::memcpy(reinterpret_cast<void*>(dst), src, n);
        ++fake::writes;
        return true;
    };
}

// First use schedules; the post-frame UI tick installs the hook.
bool prepared() {
    const bool available = status_now().available == 1;
    tick();
    return available && entscreens::g_on.load();
}

// ---------------------------------------------------------------------------------------------------------------------

void es_table_and_install() {
    setup();
    CHECK(T()->header.size == sizeof(KilnUiEntityScreensApi) && T()->header.version == KILN_UI_ENTITY_SCREENS_VERSION &&
              T()->status && T()->request && T()->cancel,
          "entity screens: an independent table {%u, %u} with status, request and cancel", T()->header.size,
          T()->header.version);
    CHECK(fake::mids.empty() && fake::raws.empty() && tick_subscriptions == 0,
          "entity screens: nothing is hooked or subscribed before the first status or request");
    CHECK(T()->status(nullptr) == KILN_ERR_INVALID_ARGUMENT, "entity screens: status without a record -> INVALID_ARGUMENT");
    KilnUiEntityScreenStatus small{};
    small.size = sizeof small - 1;
    CHECK(T()->status(&small) == KILN_ERR_INVALID_ARGUMENT && fake::mids.empty(),
          "entity screens: a status record smaller than v1 -> INVALID_ARGUMENT, nothing hooked");
    KilnUiEntityScreenStatus s{};
    std::memset(s.reason, 'x', sizeof s.reason);
    s.size = sizeof s;
    CHECK(T()->status(&s) == KILN_OK && s.available == 1 && s.reason[0] == 0 && s.pending == 0 &&
              s.screens == ((1u << NPC) | (1u << STATION)),
          "entity screens: on the measured build with every name: available, both crafting kinds, no reason (%u %#x "
          "'%.40s')",
          s.available, s.screens, s.reason);
    CHECK(fake::mids.empty() && tick_subscriptions == 1,
          "entity screens: the first status schedules the hook without patching on the caller's thread");
    tick();
    size_t mid_on = 0;
    for (const auto& m : fake::mids) mid_on += m.target == addr(merge_code) && m.label == kMergeLabel;
    CHECK(mid_on == 1 && fake::mids.size() == 1 && fake::raws.empty() && tick_subscriptions == 1,
          "entity screens: one mid hook at the player-UI update's merge point, one UI tick (%zu mids, %zu raws, %d ticks)",
          fake::mids.size(), fake::raws.size(), tick_subscriptions);
    status_now();
    ask(fake::owner("mod:install"), 500);
    CHECK(fake::mids.size() == 1 && tick_subscriptions == 1 && writes.empty() && setter_calls.empty(),
          "entity screens: later calls install nothing again; a request alone writes nothing");
    CHECK(status_now().pending == 1, "entity screens: status counts the open request");
}

void es_arguments() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:args");
    uint64_t id = 77;
    CHECK(T()->request(o, 500, NPC, &on_done, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT,
          "entity screens args: no id out -> INVALID_ARGUMENT");
    CHECK(ask_rc(0, 500, NPC, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "entity screens args: owner 0 -> INVALID_ARGUMENT, id 0");
    id = 77;
    CHECK(ask_rc(o, 0, NPC, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "entity screens args: target 0 -> INVALID_ARGUMENT, id 0");
    id = 77;
    CHECK(ask_rc(o, 500, 0, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "entity screens args: screen 0 -> INVALID_ARGUMENT, id 0");
    id = 77;
    CHECK(T()->request(o, 500, NPC, nullptr, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "entity screens args: no done -> INVALID_ARGUMENT, id 0");
    id = 77;
    CHECK(ask_rc(o, 500, 3, &id) == KILN_ERR_UNAVAILABLE && id == 0,
          "entity screens args: a kind this build does not open (3) -> UNAVAILABLE, id 0");
    const KilnOwner gone = fake::owner("mod:gone");
    fake::revoke(gone);
    id = 77;
    CHECK(ask_rc(gone, 500, NPC, &id) == KILN_ERR_REVOKED && id == 0, "entity screens args: a retired owner -> REVOKED, id 0");
    const uint64_t a = ask(o, 500), b = ask(o, 600, STATION);
    CHECK(a != 0 && b != 0 && a != b, "entity screens args: ids are not 0 and differ");
    for (int i = 0; i < 3; ++i) tick();
    CHECK(got.empty() && setter_calls.empty() && writes.empty(),
          "entity screens args: refused requests never call done; nothing asked without an update");
}

void es_unavailable() {
    struct Case {
        const char* name;
        std::function<void()> make;
        const char* reason_part;
        bool row_off;
    };
    const Case cases[] = {
        {"a dedicated server", [] { fake::client_side = false; }, "server", false},
        {"another client build", [] { image_sha = std::string(64, '0'); }, "measured", true},
        {"the feature did not resolve", [] { open.clear(); }, "ui.entity_screens", true},
        {"a symbol is missing", [] { fake::symbols.erase("ui/EntityScreenSetter"); }, "EntityScreenSetter", true},
        {"a constant is missing", [] { fake::constants.erase("ui/entity_screens.workshop"); }, "entity_screens.workshop",
         true},
        {"a constant is not the measured one", [] { fake::constants["ui/entity_screens.target"] = 0x2c54; },
         "entity_screens.target", true},
        {"the capability row is off", [] { fake::rows.erase(kRow); }, "ui.entity_screens", false},
    };
    for (const auto& c : cases) {
        setup();
        c.make();
        const KilnOwner o = fake::owner("mod:unavailable");
        const KilnUiEntityScreenStatus s = status_now();
        uint64_t id = 9;
        const KilnResult rc = ask_rc(o, 500, NPC, &id);
        for (int i = 0; i < 3; ++i) step();
        const bool row = std::find(fake::rows_off.begin(), fake::rows_off.end(), std::string(kRow)) != fake::rows_off.end();
        CHECK(s.available == 0 && s.screens == 0 && std::strstr(s.reason, c.reason_part) && rc == KILN_ERR_UNAVAILABLE &&
                  id == 0 && got.empty() && setter_calls.empty() && writes.empty() && row == c.row_off,
              "entity screens unavailable: %s -> status 0 ('%s'), request UNAVAILABLE with id 0, no done, nothing "
              "written, row off %d",
              c.name, s.reason, row);
    }
    setup();
    image_sha = std::string(64, '1');
    entity_screens_boot();
    CHECK(std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string(kRow)) == 1 && fake::mids.empty(),
          "entity screens unavailable: at boot another client build turns the row off, nothing hooked");
    setup();
    entity_screens_boot();
    CHECK(fake::rows_off.empty() && fake::mids.empty(), "entity screens unavailable: at boot the measured build stays on");
    // kiln.ui publishes its UI tick after the core started: not there yet is no verdict, the next call tries again
    setup();
    ticks_ok = false;
    KilnUiEntityScreenStatus s = status_now();
    const bool before = s.available == 0 && std::strstr(s.reason, "UI tick") && fake::mids.empty();
    ticks_ok = true;
    s = status_now();
    tick();
    CHECK(before && s.available == 1 && tick_subscriptions == 2 && fake::mids.size() == 1,
          "entity screens unavailable: without kiln.ui's UI tick nothing is hooked; once it is there the next tick "
          "installs");
    // kiln.hooks refuses the deferred install: requests queued before it end UNAVAILABLE once, later ones are refused
    setup();
    fake::hook_result = KILN_ERR_UNAVAILABLE;
    const KilnOwner o = fake::owner("mod:install-refused");
    const uint64_t queued = ask(o, 500);
    CHECK(queued != 0 && got.empty() && fake::mids.empty(),
          "entity screens unavailable: a request can queue before the deferred install");
    tick();
    uint64_t id = 9;
    const KilnUiEntityScreenStatus after = status_now();
    CHECK(after.available == 0 && std::strstr(after.reason, "hook") && ended(queued, KILN_UI_ENTITY_SCREEN_UNAVAILABLE) &&
              std::strstr(result_of(queued)->reason.c_str(), "hook") && ask_rc(o, 500, NPC, &id) == KILN_ERR_UNAVAILABLE &&
              id == 0 && setter_calls.empty() &&
              std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string(kRow)) == 1,
          "entity screens unavailable: a refused deferred install ends queued requests UNAVAILABLE, later calls refuse, "
          "the row is off ('%s')",
          after.reason);
    for (int i = 0; i < 2; ++i) step();
    CHECK(results_of(queued) == 1 && setter_calls.empty(), "entity screens unavailable: delivered exactly once");
}

void es_install_on_ui_tick() {
    setup();
    const KilnOwner o = fake::owner("mod:worker-install");
    uint64_t id = 0;
    bool available = false;
    std::thread first([&] {
        available = status_now().available != 0;
        id = ask(o, 500);
    });
    first.join();
    CHECK(available && id != 0 && fake::mids.empty() && tick_subscriptions == 1,
          "entity screens lazy install: a worker's status and request queue work but never patch game code");
    update();
    CHECK(setter_calls.empty() && writes.empty(), "entity screens lazy install: no hook, nothing asked before the tick");
    tick();
    CHECK(fake::mids.size() == 1 && got.empty(),
          "entity screens lazy install: the post-frame UI tick installs once without ending the queued request");
    step();
    update();
    ui_frame();
    CHECK(ended(id, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1,
          "entity screens lazy install: the queued request is asked after the install and ends OPENED");
}

void es_install_publication() {
    setup();
    const KilnOwner o = fake::owner("mod:publish");
    const uint64_t a = ask(o, 500);
    // kiln.hooks publishes the handler before hook_mid returns: the game's update can reach it at once. Everything the
    // handler reads is published before; until the hook is recorded as in, it asks nothing.
    const auto saved = env().hook_mid;
    env().hook_mid = [](uintptr_t t, const char* label, KilnMidFn fn) -> KilnResult {
        fake::mids.push_back({t, label, fn});
        update();
        return KILN_OK;
    };
    tick();
    env().hook_mid = saved;
    CHECK(fake::mids.size() == 1 && setter_calls.empty() && writes.empty() && regs_kept,
          "entity screens install: an update racing the install is harmless (nothing asked, registers kept)");
    step();
    update();
    ui_frame();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1 && writes.size() == 2,
          "entity screens install: the next update asks once with the published layout");
}

void es_reentry_and_exception() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:reentry");
    const uint64_t a = ask(o, 500);
    ask(o, 600, STATION);
    // the setter's call reaches the merge point again on this thread (a nested update): the nested one does nothing
    static int depth = 0;
    const auto saved = env().call_screen_setter;
    env().call_screen_setter = [](uintptr_t fn, uintptr_t play, uint8_t screen) {
        setter_calls.push_back({play, screen});
        reinterpret_cast<uint8_t*>(play)[kHudAt] = screen;
        if (depth++ == 0) update();
        --depth;
        return fn == addr(setter_code);
    };
    update();
    env().call_screen_setter = saved;
    CHECK(setter_calls.size() == 1 && writes.size() == 2 && !entscreens::t_in_merge && regs_kept,
          "entity screens reentry: one ask; the nested merge point asks nothing; the thread flag is restored");
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens reentry: the outer request ends normally");

    setup();
    prepared();
    const KilnOwner f = fake::owner("mod:exception");
    const uint64_t b = ask(f, 500), c = ask(f, 600, STATION);
    env().call_screen_setter = [](uintptr_t, uintptr_t, uint8_t) -> bool { throw std::runtime_error("setter exception"); };
    bool escaped = false;
    try {
        update();
    } catch (...) {
        escaped = true;
    }
    in_mid = false;
    env().call_screen_setter = saved;
    tick();
    CHECK(!escaped && !entscreens::t_in_merge && !entscreens::g_on.load() && ended(b, KILN_UI_ENTITY_SCREEN_FAILED) &&
              ended(c, KILN_UI_ENTITY_SCREEN_FAILED) && status_now().available == 0,
          "entity screens exception: the update goes on, the thread flag is restored, every request FAILED, off");
}

void es_open_npc() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:open");
    put32(play_mem, kWorkshopAt, 0x5555);  // the workshop of a station the player used before
    int user = 1;
    const uint64_t a = ask(o, 500, NPC, &user);
    CHECK(a != 0 && setter_calls.empty() && writes.empty(), "entity screens open: queued, nothing asked yet");
    update(other_mem, kOther);
    CHECK(setter_calls.empty() && writes.empty() && get32(other_mem, kTargetAt) == 0,
          "entity screens open: another entity's player-UI update is never the one asked");
    put32(play_mem, kEntityAt, 0);  // a play data before its first update names no entity yet
    update(play_mem, kLocal);
    CHECK(setter_calls.empty() && writes.empty(), "entity screens open: a play data not yet naming the local player waits");
    update();
    CHECK(writes.size() == 2 && writes[0].at == kWorkshopAt && writes[0].value == 0 && writes[1].at == kTargetAt &&
              writes[1].value == 500 && setter_calls.size() == 1 && setter_calls[0].play == addr(play_mem) &&
              setter_calls[0].screen == kNpc,
          "entity screens open: the local player's update clears the old workshop, binds the target, then selects "
          "NpcCrafting (%zu writes, %zu setter calls)",
          writes.size(), setter_calls.size());
    CHECK(play_mem[kHudAt] == kNpc && get32(play_mem, kTargetAt) == 500 && get32(play_mem, kWorkshopAt) == kNpcWorkshop,
          "entity screens open: the game's update read the NPC's own workshop (not the old one)");
    CHECK(got.empty() && status_now().pending == 1, "entity screens open: not decided inside the update that asked");
    ui_frame();
    CHECK(got.empty(), "entity screens open: the UI frame alone decides nothing (the next update looks)");
    update();
    CHECK(got.empty(), "entity screens open: decided in the update, delivered after the next UI frame");
    ui_frame();
    const Got* r = result_of(a);
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && r->r.target == 500 && r->r.screen == NPC && r->reason.empty() &&
              !r->in_mid && r->user == &user,
          "entity screens open: OPENED with target, screen and user, no reason, outside the update");
    for (int i = 0; i < 5; ++i) step();
    CHECK(setter_calls.size() == 1 && writes.size() == 2 && got.size() == 1 && status_now().pending == 0,
          "entity screens open: one ask, one done; nothing more written after it");
    CHECK(regs_kept, "entity screens open: the mid hook leaves every register as it found it");
}

void es_open_station() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:station");
    const uint64_t a = ask(o, 600, STATION);
    step();
    update();
    ui_frame();
    CHECK(setter_calls.size() == 1 && setter_calls[0].screen == kStation && ended(a, KILN_UI_ENTITY_SCREEN_OPENED) &&
              result_of(a)->r.screen == STATION && get32(play_mem, kWorkshopAt) == kStationWorkshop,
          "entity screens station: StationBasedCrafting selected, its workshop read by the game, OPENED");
    // the same entity again while its screen shows: asked again, OPENED again
    const uint64_t b = ask(o, 600, STATION);
    step();
    update();
    ui_frame();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 2, "entity screens station: asked again, OPENED");
}

void es_not_opened() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:refused");
    // an entity without a crafting workshop: the old workshop is cleared and never reused; the game goes back to the HUD
    put32(play_mem, kWorkshopAt, 0x5555);
    const uint64_t a = ask(o, 700);
    update();
    const uint32_t after_ask = get32(play_mem, kWorkshopAt);
    ui_frame();
    update();
    ui_frame();
    CHECK(after_ask == 0 && ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NO_WORKSHOP) &&
              std::strstr(result_of(a)->reason.c_str(), "workshop") && play_mem[kHudAt] == kInGame,
          "entity screens refused: no workshop -> NOT_OPENED NO_WORKSHOP ('%s'); the stale workshop was cleared",
          result_of(a) ? result_of(a)->reason.c_str() : "");
    // an entity this client does not have
    const uint64_t b = ask(o, 999);
    step();
    update();
    ui_frame();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_TARGET_GONE) &&
              std::strstr(result_of(b)->reason.c_str(), "world"),
          "entity screens refused: an entity not in the client's world -> NOT_OPENED TARGET_GONE ('%s')",
          result_of(b) ? result_of(b)->reason.c_str() : "");
    // the game's own interaction takes another target and screen before it shows
    const uint64_t c = ask(o, 500);
    update();
    put32(play_mem, kTargetAt, 600);
    play_mem[kHudAt] = kStation;
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_REPLACED),
          "entity screens refused: another target took the screen -> NOT_OPENED REPLACED");
    // the player closes it before the first UI frame
    play_mem[kHudAt] = kInGame;
    const uint64_t d = ask(o, 500);
    update();
    play_mem[kHudAt] = kInGame;
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_REPLACED),
          "entity screens refused: the screen closed before it showed -> NOT_OPENED REPLACED");
    // the entity leaves after the UI frame showed the screen: OPENED (it showed), and the game closes it itself
    play_mem[kHudAt] = kInGame;
    const uint64_t e = ask(o, 500);
    update();
    world.erase(500);
    ui_frame();
    update();
    ui_frame();
    step();
    CHECK(ended(e, KILN_UI_ENTITY_SCREEN_OPENED) && get32(play_mem, kTargetAt) == 0 && play_mem[kHudAt] == kInGame,
          "entity screens refused: the entity left after the screen showed -> OPENED; the game cleared the target and "
          "went back to the HUD");
}

void es_waits() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:waits");
    const uint32_t frames = KILN_UI_ENTITY_SCREENS_FRAMES;
    // the local player's update never comes
    const uint64_t a = ask(o, 500);
    for (uint32_t i = 1; i < frames; ++i) {
        update(other_mem, kOther);
        tick();
    }
    const bool none = got.empty();
    tick();
    CHECK(none && ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NO_UPDATE) && setter_calls.empty() &&
              writes.empty(),
          "entity screens waits: no local player's update in %u UI frames -> NOT_OPENED NO_UPDATE, nothing written",
          frames);
    // the HUD is hidden (NoUi, or no HUD screen yet) the whole wait
    for (uint8_t hidden : {kNoUi, uint8_t(0)}) {
        play_mem[kHudAt] = hidden;
        const uint64_t b = ask(o, 500);
        for (uint32_t i = 1; i < frames; ++i) step();
        const bool waiting = !result_of(b);
        step();
        CHECK(waiting && ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_HUD_HIDDEN) &&
                  setter_calls.empty() && writes.empty() && play_mem[kHudAt] == hidden,
              "entity screens waits: HUD screen %u the whole wait -> NOT_OPENED HUD_HIDDEN, never asked", hidden);
    }
    // the HUD comes back within the wait: asked then
    play_mem[kHudAt] = kNoUi;
    const uint64_t c = ask(o, 500);
    for (int i = 0; i < 5; ++i) step();
    play_mem[kHudAt] = kInGame;
    step();
    update();
    ui_frame();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1,
          "entity screens waits: asked once the HUD shows again, OPENED");
    // asked, and no later update to look in
    play_mem[kHudAt] = kInGame;
    const uint64_t d = ask(o, 500);
    update();
    for (uint32_t i = 1; i < frames; ++i) tick();
    const bool open_yet = !result_of(d);
    tick();
    CHECK(open_yet && ended(d, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_SEEN),
          "entity screens waits: asked, no update in %u UI frames after -> NOT_OPENED NOT_SEEN", frames);
    // an update before any UI frame after the ask does not decide
    play_mem[kHudAt] = kInGame;
    const uint64_t e = ask(o, 500);
    update();
    update();
    update();
    const bool undecided = !result_of(e);
    ui_frame();
    update();
    ui_frame();
    CHECK(undecided && ended(e, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens waits: the look needs a UI frame first");
}

void es_world() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:world");
    // no local player (the main menu, loading) when requested
    fake::client = ClientNow{0, 3, 9000};
    const uint64_t a = ask(o, 500);
    CHECK(a != 0 && got.empty(), "entity screens world: a request outside a world is taken (OK, an id)");
    tick();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_IN_WORLD) && setter_calls.empty() &&
              status_now().pending == 0,
          "entity screens world: ... and ends NOT_OPENED NOT_IN_WORLD after the next UI frame, never asked");
    // another client world before it was asked
    fake::client = ClientNow{kLocal, 3, 9000};
    const uint64_t b = ask(o, 500);
    fake::client.session = 4;
    update();
    tick();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED) && setter_calls.empty(),
          "entity screens world: the world changed before it was asked -> NOT_OPENED WORLD_CHANGED, never asked");
    // the world ends after it was asked (the next UI frame sees another session)
    const uint64_t c = ask(o, 500);
    update();
    fake::client = ClientNow{0, 5, 0};
    tick();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED) && setter_calls.size() == 1,
          "entity screens world: the world changed after it was asked -> NOT_OPENED WORLD_CHANGED");
}

void es_world_stops_without_a_new_session() {
    // kiln.client's client_session counts world starts, not stops (client.cpp c_state, tick.cpp): returning to the
    // menu clears local_player but keeps the last session number. Cover both waiting and already-asked requests.
    for (bool asked : {false, true}) {
        setup();
        prepared();
        const uint64_t id = ask(fake::owner("mod:world-stop"), 500);
        if (asked) update();
        fake::client.local_player = 0;
        tick();
        CHECK(ended(id, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED) &&
                  status_now().pending == 0 && setter_calls.size() == size_t(asked),
              "entity screens world: stopping without incrementing client_session ends %s request WORLD_CHANGED at the "
              "next UI tick, not a wait timeout",
              asked ? "an asked" : "a waiting");
        for (uint32_t i = 0; i < KILN_UI_ENTITY_SCREENS_FRAMES; ++i) tick();
        CHECK(results_of(id) == 1 && setter_calls.size() == size_t(asked),
              "entity screens world: a stopped world's request ends once and is never asked in the menu");
    }
}

void es_order_and_bound() {
    setup();
    prepared();
    const KilnOwner x = fake::owner("mod:x"), y = fake::owner("mod:y");
    const uint64_t a = ask(x, 500, NPC), b = ask(y, 600, STATION);
    step();
    CHECK(setter_calls.size() == 1 && setter_calls[0].screen == kNpc && get32(play_mem, kTargetAt) == 500,
          "entity screens order: one at a time, the first first");
    update();
    ui_frame();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && !result_of(b) && setter_calls.size() == 1,
          "entity screens order: the second waits until the first ended");
    step();
    update();
    ui_frame();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 2 && setter_calls[1].screen == kStation &&
              got.size() == 2 && got[0].r.id == a && got[1].r.id == b,
          "entity screens order: then the second (another mod's), each end to its own request in order");
    setup();
    prepared();
    const KilnOwner z = fake::owner("mod:many");
    int ok = 0;
    for (uint32_t i = 0; i < KILN_UI_ENTITY_SCREENS_WAITING; ++i) ok += ask(z, 500) != 0;
    uint64_t id = 5;
    const KilnResult rc = ask_rc(z, 500, NPC, &id);
    CHECK(ok == int(KILN_UI_ENTITY_SCREENS_WAITING) && rc == KILN_ERR_BUFFER_TOO_SMALL && id == 0 &&
              status_now().pending == KILN_UI_ENTITY_SCREENS_WAITING,
          "entity screens bound: %u open, the next is refused (BUFFER_TOO_SMALL, id 0)", KILN_UI_ENTITY_SCREENS_WAITING);
    step();
    update();
    ui_frame();
    CHECK(got.size() == 1 && ask(z, 500) != 0, "entity screens bound: once one ended there is room again");
}

void es_cancel() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:cancel"), other = fake::owner("mod:other");
    const uint64_t a = ask(o, 500), b = ask(o, 600, STATION);
    CHECK(T()->cancel(o, b) == KILN_OK && got.empty(), "entity screens cancel: a waiting request -> OK, done after a frame");
    tick();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_CANCELLED) && !result_of(b)->reason.empty() && result_of(b)->r.target == 600,
          "entity screens cancel: it ends CANCELLED with a reason ('%s')", result_of(b) ? result_of(b)->reason.c_str() : "");
    CHECK(T()->cancel(other, a) == KILN_ERR_NOT_FOUND, "entity screens cancel: another owner's request -> NOT_FOUND");
    CHECK(T()->cancel(0, a) == KILN_ERR_INVALID_ARGUMENT && T()->cancel(o, 0) == KILN_ERR_INVALID_ARGUMENT,
          "entity screens cancel: owner or id 0 -> INVALID_ARGUMENT");
    CHECK(T()->cancel(o, 999999) == KILN_ERR_NOT_FOUND, "entity screens cancel: an unknown id -> NOT_FOUND");
    update();
    CHECK(setter_calls.size() == 1 && setter_calls[0].screen == kNpc,
          "entity screens cancel: the cancelled one is never asked; another owner's cancel left the first");
    const size_t written = writes.size();
    CHECK(T()->cancel(o, a) == KILN_OK, "entity screens cancel: an asked request -> OK");
    for (int i = 0; i < 3; ++i) step();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_CANCELLED) && writes.size() == written && setter_calls.size() == 1 &&
              play_mem[kHudAt] == kNpc,
          "entity screens cancel: ends CANCELLED once; nothing more written, the game's screen stays as it is");
    CHECK(T()->cancel(o, a) == KILN_ERR_NOT_FOUND, "entity screens cancel: a second cancel -> NOT_FOUND");
    // decided, its done not delivered yet: too late to cancel
    play_mem[kHudAt] = kInGame;
    const uint64_t c = ask(o, 500);
    step();
    update();
    CHECK(T()->cancel(o, c) == KILN_ERR_NOT_FOUND, "entity screens cancel: after the look (done on its way) -> NOT_FOUND");
    tick();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens cancel: ... and the result is delivered once");
}

void es_revoked() {
    setup();
    prepared();
    const KilnOwner x = fake::owner("mod:leaving"), y = fake::owner("mod:staying");
    const uint64_t decided = ask(x, 500);
    step();
    update();  // decided, not delivered
    const uint64_t asked = ask(x, 600, STATION);
    update();  // asked
    const uint64_t waiting = ask(x, 500), staying = ask(y, 500);
    CHECK(setter_calls.size() == 2, "entity screens revoke: the leaving owner's second request was asked");
    fake::revoke(x);
    for (int i = 0; i < 2; ++i) step();
    update();
    ui_frame();
    CHECK(!result_of(decided) && !result_of(asked) && !result_of(waiting),
          "entity screens revoke: the owner's requests (decided, asked, waiting) go without a call");
    CHECK(ended(staying, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 3,
          "entity screens revoke: another owner's request is asked next and ends");
    uint64_t id = 4;
    CHECK(ask_rc(x, 500, NPC, &id) == KILN_ERR_REVOKED && id == 0, "entity screens revoke: the retired owner is refused");
}

void es_fault() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:fault");
    const uint64_t a = ask(o, 500), b = ask(o, 600, STATION);
    setter_faults = true;
    update();
    tick();
    const KilnUiEntityScreenStatus s = status_now();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_FAILED) && ended(b, KILN_UI_ENTITY_SCREEN_FAILED) &&
              std::strstr(result_of(a)->reason.c_str(), "fault") && result_of(a)->reason == result_of(b)->reason,
          "entity screens fault: the setter faulted: every request (asked, waiting) ends FAILED ('%s')",
          result_of(a) ? result_of(a)->reason.c_str() : "");
    CHECK(s.available == 0 && s.screens == 0 && std::strstr(s.reason, "fault") &&
              std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string(kRow)) == 1 &&
              fake::logged("ui.entity_screens") >= 1 && regs_kept,
          "entity screens fault: off for the session: status says why, the row is off, kiln.log says so, the update "
          "goes on");
    setter_faults = false;
    uint64_t id = 3;
    CHECK(ask_rc(o, 500, NPC, &id) == KILN_ERR_UNAVAILABLE && id == 0, "entity screens fault: a later request -> UNAVAILABLE");
    for (int i = 0; i < 3; ++i) step();
    CHECK(setter_calls.size() == 1 && got.size() == 2, "entity screens fault: the setter is never called again");
    // a write that faults turns it off the same way, before the setter
    setup();
    prepared();
    write_fault_at = addr(play_mem) + kTargetAt;
    const uint64_t c = ask(fake::owner("mod:writefault"), 500);
    update();
    tick();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_FAILED) && setter_calls.empty() && status_now().available == 0,
          "entity screens fault: a write fault -> FAILED, the setter not called, off");
}

void es_fault_status_race() {
    const auto saved_row = env().row_available;
    static std::thread* fault_thread = nullptr;
    bool stayed_off = true;
    for (int attempt = 0; attempt < 32 && stayed_off; ++attempt) {
        setup();
        prepared();
        // Hold the state lock so the faulting thread pauses before recording its permanent refusal. A status on another
        // thread must not take an intermediate "hook off, ready still 1" as leave to install again.
        std::unique_lock lk(entscreens::g->mu);
        std::atomic<bool> started{false};
        std::thread fault([&] {
            started.store(true);
            entscreens::off(KILN_UI_ENTITY_SCREEN_FAILED, "setter fault");
        });
        fault_thread = &fault;
        while (!started.load()) std::this_thread::yield();
        for (int spin = 0; spin < 1000 && entscreens::g_on.load(); ++spin) std::this_thread::yield();
        env().row_available = [](const char* name) {
            const bool available = fake::rows.count(name) != 0;  // the capability read can precede the fault report
            if (fault_thread && fault_thread->joinable()) fault_thread->join();
            return available;
        };
        lk.unlock();
        status_now();
        if (fault.joinable()) fault.join();
        fault_thread = nullptr;
        tick();
        stayed_off = status_now().available == 0 && fake::mids.size() == 1;
        env().row_available = saved_row;
    }
    CHECK(stayed_off, "entity screens fault race: a concurrent status never installs again after a fault");
}

void es_delivery() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:delivery");
    int ua = 1, ub = 2;
    uint64_t a = 0;
    ask_rc(o, 500, NPC, &a, &ua, &throwing_done);
    step();
    update();
    ui_frame();
    const uint64_t b = ask(o, 600, STATION, &ub);
    step();
    update();
    ui_frame();
    CHECK(results_of(a) == 1 && result_of(a)->user == &ua && ended(b, KILN_UI_ENTITY_SCREEN_OPENED) &&
              result_of(b)->user == &ub && fake::logged("done") >= 1,
          "entity screens delivery: a done() that throws is contained (kiln.log) and the next request ends");
    // a done() that requests again: queued, ends later
    uint64_t again = 0;
    const uint64_t c = ask(o, 500);
    on_got = [&](const KilnUiEntityScreenResult*) { again = ask(o, 600, STATION); };
    step();
    update();
    ui_frame();
    CHECK(again != 0 && results_of(c) == 1 && !result_of(again), "entity screens delivery: done() may request again");
    step();
    update();
    ui_frame();
    CHECK(ended(again, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens delivery: ... and that request ends too");
    for (const auto& g : got)
        CHECK(!g.in_mid, "entity screens delivery: done(%llu) ran after the UI frame, not inside the update",
              static_cast<unsigned long long>(g.r.id));
}

}  // namespace estest

static void native_entity_screens_tests() {
    estest::es_table_and_install();
    estest::es_install_on_ui_tick();
    estest::es_install_publication();
    estest::es_arguments();
    estest::es_unavailable();
    estest::es_open_npc();
    estest::es_open_station();
    estest::es_not_opened();
    estest::es_waits();
    estest::es_world();
    estest::es_world_stops_without_a_new_session();
    estest::es_order_and_bound();
    estest::es_cancel();
    estest::es_revoked();
    estest::es_reentry_and_exception();
    estest::es_fault();
    estest::es_fault_status_race();
    estest::es_delivery();
    if (estest::write_before) env().write = estest::write_before;  // the shared fake's write for the tests after these
}
