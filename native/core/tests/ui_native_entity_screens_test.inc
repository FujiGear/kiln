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

constexpr const char* kMeasured = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77";     // 26430625
constexpr const char* kMeasuredNew = "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c";  // 27054636
constexpr const char* kRow = "ui.entity_screens";
constexpr const char* kMergeLabel = "ui.entity_screens/PlayerUiMerge";
constexpr uint32_t kTargetAt = 0x2c50, kWorkshopAt = 0x2e48, kHudAt = 0x1cd8;
uint32_t kEntityAt = 0x18;  // play.entity: +0x18 on client 26430625, +0x20 on 27054636 (es_builds sets it)
constexpr uint8_t kInGame = 1, kStation = 25, kNpc = 27, kNoUi = 51;
constexpr uint32_t kLocal = 77, kOther = 901;
constexpr uint32_t kNpcWorkshop = 0x4da88f73, kStationWorkshop = 0x11;
constexpr uint32_t NPC = KILN_UI_ENTITY_SCREEN_NPC_CRAFTING, STATION = KILN_UI_ENTITY_SCREEN_STATION_CRAFTING;

alignas(16) uint8_t merge_code[16], setter_code[16];  // the hook site's and the setter's stand-ins
alignas(16) uint8_t play_mem[0x4000], other_mem[0x4000];  // the local player's play data, another entity's
// v2 (0.2.0-dev.32.3): the play data's model list, the player's base byte and factory row, the altar bytes; the game's
// update rebuilds them from these sets (only with v2_world on: the v1 tests keep their world)
constexpr uint32_t kModelsAt = 0x3060, kCountAt = 0x3068, kStride = 0x8f70, kRowAt = 0x2cc0, kBaseAt = 0x83c,
                   kLevelAt = 0x2cac, kAltarBaseAt = 0x2c68;
constexpr uint8_t kChestHud = 22, kFactoryHud = 28, kAltarHud = 12;
alignas(16) uint8_t models_mem[4 * kStride];
bool v2_world = false;
std::set<uint32_t> inventories;      // entities whose inventory the client has (the player's model, a target's)
std::set<uint32_t> station_rows;     // stations with a factory row the client finds (in the player's base)
std::set<uint32_t> altars;           // entities with altar data (ClientBaseIdComponent, level)
bool in_base = true;                 // the local player stands in a base
std::string image_sha;
std::set<std::string> open;
// sigdb::qualified as the core answers it over client.d/ui-entity-screens.json's data (sigdb_problem_test.cpp tests the
// core's): each feature's measured builds, each with its own values (play.entity +0x20, base_valid +0x844 and the
// altar level +0x2cb0 on 27054636); ui.entity_screens.view_item names only 26430625 (27054636 has no
// ClientInteractionLock).
bool fake_qualified(const char* f, std::string* why);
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
    if (v2_world && p == play_mem) {  // what player_ui hydrates after the merge point (client 26430625)
        const uint32_t tt = get32(p, kTargetAt);
        p[kBaseAt] = in_base ? 1 : 0;
        uint64_t row = in_base && tt && station_rows.count(tt) ? 0xBEEF0 : 0;
        std::memcpy(p + kRowAt, &row, 8);
        p[kLevelAt] = p[kAltarBaseAt] = tt && altars.count(tt) ? 1 : 0;
        uint64_t n = 0;
        auto add = [&](uint32_t id) { std::memcpy(models_mem + n++ * kStride, &id, 4); };
        if (inventories.count(entity)) add(entity);
        if (tt && inventories.count(tt)) add(tt);
        const uintptr_t list = addr(models_mem);
        std::memcpy(p + kModelsAt, &list, 8);
        std::memcpy(p + kCountAt, &n, 8);
    }
}
bool model_of(uint32_t id) {
    uint64_t n = 0;
    std::memcpy(&n, play_mem + kCountAt, 8);
    for (uint64_t i = 0; i < n; ++i)
        if (get32(models_mem, static_cast<uint32_t>(i * kStride)) == id) return true;
    return false;
}
void tick() {
    if (tick_fn) tick_fn(++ui_frames, tick_user);
}
// One UI frame: the HUD dispatcher's crafting cases (no target or no workshop: back to the HUD), then the UI tick.
void ui_frame() {
    uint8_t& hud = play_mem[kHudAt];
    if ((hud == kNpc || hud == kStation) && (!get32(play_mem, kTargetAt) || !get32(play_mem, kWorkshopAt))) hud = kInGame;
    if (v2_world) {
        const uint32_t t = get32(play_mem, kTargetAt);
        // ChestWindow: either model missing -> toggleHudScreen(1); mode 2 without a row draws nothing and stays up
        if ((hud == kChestHud || hud == kFactoryHud) && (!model_of(t) || !model_of(get32(play_mem, kEntityAt))))
            hud = kInGame;
        // the altar UI: no level or no base data -> toggleHudScreen(1)
        if (hud == kAltarHud && (!play_mem[kLevelAt] || !play_mem[kAltarBaseAt])) hud = kInGame;
    }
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

bool fake_qualified(const char* f, std::string* why) {
    using Table = std::map<std::string, int64_t>;
    const std::string feature = f;
    const bool now = image_sha == kMeasuredNew;
    std::vector<std::string> builds = {kMeasured, kMeasuredNew};
    Table want;
    if (feature == "ui.entity_screens")
        want = {{"ui/entity_screens.target", 0x2c50}, {"ui/entity_screens.workshop", 0x2e48},
                {"ui/entity_screens.hud", 0x1cd8}, {"ui/entity_screens.entity", now ? 0x20 : 0x18}};
    else if (feature == "ui.entity_screens.chest")
        want = {{"ui/entity_chest.target", 0x2c50}, {"ui/entity_chest.models", 0x3060}, {"ui/entity_chest.count", 0x3068},
                {"ui/entity_chest.stride", 0x8f70}, {"ui/entity_chest.entity", now ? 0x20 : 0x18}};
    else if (feature == "ui.entity_screens.factory")
        want = {{"ui/entity_factory.row", 0x2cc0}, {"ui/entity_factory.base_valid", now ? 0x844 : 0x83c}};
    else if (feature == "ui.entity_screens.altar")
        want = {{"ui/entity_altar.hud", 0x1cd8}, {"ui/entity_altar.level", now ? 0x2cb0 : 0x2cac},
                {"ui/entity_altar.base", 0x2c68}};
    else if (feature == "ui.entity_screens.view_item")
        builds = {kMeasured};
    else if (feature != "ui.entity_screens.view")
        return *why = feature + " names no build it was measured on", false;
    if (std::find(builds.begin(), builds.end(), image_sha) == builds.end())
        return *why = feature + (builds.size() > 1 ? " is measured on game builds 26430625, 27054636 only; this game is "
                                                     "another build"
                                                   : " is measured on game build 26430625 only; this game is another build"),
               false;
    for (const auto& [n, v] : want) {
        const auto it = fake::constants.find(n);
        if (it == fake::constants.end()) return *why = n + " did not resolve", false;
        if (it->second != v) {
            char text[96];
            std::snprintf(text, sizeof text, " is %#llx, not the %#llx measured on this build",
                          static_cast<unsigned long long>(it->second), static_cast<unsigned long long>(v));
            return *why = n + text, false;
        }
    }
    return true;
}

void setup() {
    fake::reset();
    entity_screens_reset_for_tests();
    std::memset(merge_code, 0x90, sizeof merge_code);
    std::memset(setter_code, 0xCC, sizeof setter_code);
    std::memset(play_mem, 0, sizeof play_mem);
    std::memset(other_mem, 0, sizeof other_mem);
    play_mem[kHudAt] = kInGame;
    kEntityAt = 0x18;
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
    e.qualified = [](const char* f, std::string* why) { return fake_qualified(f, why); };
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


// ---- v2 (0.2.0-dev.32.3): a chest, a factory or a Flame Altar, after the server's yes --------------------------------
constexpr uint32_t CHEST = KILN_UI_ENTITY_SCREEN_STORAGE_CHEST, FACTORY = KILN_UI_ENTITY_SCREEN_FACTORY,
                   ALTAR = KILN_UI_ENTITY_SCREEN_FLAME_ALTAR;
constexpr uint32_t kChest = 800, kStationE = 810, kAltar = 820, kNoInv = 830;
struct Asked {
    uint64_t id;
    uint32_t target, screen;
};
std::vector<Asked> asked_server;
uint32_t link_sends = 1;                       // the link's answer to the question (0: no server to ask)
std::function<void(const Asked&)> on_asked;    // e.g. a host answering inside the question
uint32_t KILN_CALL fake_ask(uint64_t id, KilnEntity target, uint32_t screen, void*) {
    asked_server.push_back({id, target, screen});
    if (on_asked) on_asked(asked_server.back());
    return link_sends;
}
// The client world's replicated view of the press rules (review-es2): ClientInteractionOffer {isOffered +8},
// ClientInteractionLock {itemUsed +0}, the InteractionLock template {requiredItem +0x10, requiredPermission +0x14},
// BasicPlayerInfos and the game's PlayerPermissions (the local player's permission bits).
constexpr uint32_t kClientOfferHash = 0x8598ad86u, kClientLockHash = 0xf4158d17u, kLockHash = 0xfba1f222u;
alignas(16) uint8_t client_world_obj[16], view_perms_code[16];
std::map<std::pair<uint32_t, uint32_t>, std::vector<uint8_t>> view_comps, view_templates;
std::vector<uint8_t> client_infos(16 * 0xa0);
uint8_t local_perms = 0xff;
bool perms_faults = false;
struct PermsCall {
    uint32_t id;
    uintptr_t infos;
};
std::vector<PermsCall> perms_calls;
uint8_t* view_comp(uint32_t hash, uint32_t e, size_t n) {
    auto& v = view_comps[{hash, e}];
    v.assign(n, 0);
    return v.data();
}
uint8_t* view_lock(uint32_t e) {  // the InteractionLock template of e
    auto& v = view_templates[{kLockHash, e}];
    v.assign(0x100, 0);
    return v.data();
}

void setup2(bool linked = true) {
    setup();
    v2_world = true;
    std::memset(models_mem, 0, sizeof models_mem);
    inventories = {kLocal, kChest, kStationE};
    station_rows = {kStationE};
    altars = {kAltar};
    in_base = true;
    for (uint32_t e : {kChest, kStationE, kAltar, kNoInv}) world[e] = 0;
    open.insert({"ui.entity_screens.chest", "ui.entity_screens.factory", "ui.entity_screens.altar"});
    for (const auto& [n, v] : std::initializer_list<std::pair<const char*, int64_t>>{
             {"ui/entity_chest.target", 0x2c50}, {"ui/entity_chest.models", kModelsAt}, {"ui/entity_chest.count", kCountAt},
             {"ui/entity_chest.stride", kStride}, {"ui/entity_chest.entity", 0x18}, {"ui/entity_factory.row", kRowAt},
             {"ui/entity_factory.base_valid", kBaseAt}, {"ui/entity_altar.hud", 0x1cd8},
             {"ui/entity_altar.level", kLevelAt}, {"ui/entity_altar.base", kAltarBaseAt}})
        fake::constants[n] = v;
    for (const auto& [n, v] : std::initializer_list<std::pair<const char*, uintptr_t>>{
             {"ui/EntityChestWindow", 0x1010}, {"ui/EntityChestCasesCallee", 0x1010}, {"ui/EntityChestRefusal", 0x1011},
             {"ui/EntityChestModelsExit", 0x1011}, {"ui/EntityFactorySilent", 0x1020}, {"ui/EntityFactoryRowExit", 0x1020},
             {"ui/EntityAltarRefusal", 0x1040}, {"ui/EntityAltarGateExit", 0x1040}})
        fake::symbols[n] = v;
    open.insert({"ui.entity_screens.view", "ui.entity_screens.view_item"});
    fake::symbols["ui/EntityViewPermissions"] = addr(view_perms_code);
    fake::symbols["ui/EntityViewPermissionsCall"] = addr(view_perms_code);
    view_comps.clear();
    view_templates.clear();
    for (uint32_t e : {kChest, kStationE, kAltar, kNoInv}) view_comp(kClientOfferHash, e, 12)[8] = 1;  // offered
    local_perms = 0xff;
    perms_faults = false;
    perms_calls.clear();
    Env& ev = env();
    ev.client_world = []() -> uintptr_t { return addr(client_world_obj); };
    ev.component = [](uintptr_t w, uint32_t hash, uint32_t e) -> uintptr_t {
        auto it = view_comps.find({hash, e});
        return w == addr(client_world_obj) && it != view_comps.end() ? addr(it->second.data()) : 0;
    };
    ev.template_component = [](uintptr_t w, uint32_t hash, uint32_t e) -> uintptr_t {
        auto it = view_templates.find({hash, e});
        return w == addr(client_world_obj) && it != view_templates.end() ? addr(it->second.data()) : 0;
    };
    ev.singleton = [](uintptr_t w, const char* name) -> uintptr_t {
        return w == addr(client_world_obj) && std::string(name) == "BasicPlayerInfos" ? addr(client_infos.data()) : 0;
    };
    ev.call_permissions = [](uintptr_t fn, uint32_t id, uintptr_t infos, uint8_t* out) {
        perms_calls.push_back({id, infos});
        if (fn != addr(view_perms_code) || perms_faults) return false;
        *out = id == kLocal && infos == addr(client_infos.data()) ? local_perms : 0;
        return true;
    };
    asked_server.clear();
    link_sends = 1;
    on_asked = nullptr;
    env().call_entity_screen_ask = [](KilnUiEntityScreenAskFn fn, uint64_t id, uint32_t target, uint32_t screen,
                                      void* user, uint32_t* sent) {
        *sent = fn(id, target, screen, user);
        return true;
    };
    if (linked) T()->link(&fake_ask, nullptr);
    update();  // the play data as the game keeps it between updates (its base byte, models, rows)
}
// The head's question goes out on the next UI tick; answer it (why) and run frames until it ends or `n` frames.
void answer_head(uint32_t why, const char* reason = nullptr) {
    const Asked a = asked_server.back();
    T()->answer(a.id, why, reason);
}

void es2_table_and_kinds() {
    setup2();
    CHECK(T()->header.version == 2 && T()->header.size == sizeof(KilnUiEntityScreensApi) && sizeof(KilnUiEntityScreensApi) == 48 &&
              T()->link && T()->answer,
          "entity screens v2: version 2, 48 bytes, link and answer appended");
    prepared();
    CHECK(status_now().screens == ((1u << NPC) | (1u << STATION) | (1u << CHEST) | (1u << FACTORY) | (1u << ALTAR)),
          "entity screens v2: every kind resolved -> screens has bits 1..5 (%#x)", status_now().screens);
    struct Case {
        const char* name;
        std::function<void()> make;
        uint32_t want;
    };
    const uint32_t v1 = (1u << NPC) | (1u << STATION);
    const Case cases[] = {
        {"no chest feature", [] { open.erase("ui.entity_screens.chest"); }, v1 | (1u << ALTAR)},
        {"no factory feature", [] { open.erase("ui.entity_screens.factory"); }, v1 | (1u << CHEST) | (1u << ALTAR)},
        {"no altar feature", [] { open.erase("ui.entity_screens.altar"); }, v1 | (1u << CHEST) | (1u << FACTORY)},
        {"a chest field not measured", [] { fake::constants["ui/entity_chest.stride"] = 0x8f78; }, v1 | (1u << ALTAR)},
        {"the factory row missing", [] { fake::constants.erase("ui/entity_factory.row"); }, v1 | (1u << CHEST) | (1u << ALTAR)},
        {"the altar's twins disagree", [] { fake::symbols["ui/EntityAltarGateExit"] = 0x9999; },
         v1 | (1u << CHEST) | (1u << FACTORY)},
        {"the chest's target field not v1's", [] { fake::constants["ui/entity_chest.target"] = 0x2c58; }, v1 | (1u << ALTAR)},
        // review-es2: no client view of the press rules, no v2 kind (never an open the client cannot check itself)
        {"no client view feature", [] { open.erase("ui.entity_screens.view"); }, v1},
        {"the client view's twins disagree", [] { fake::symbols["ui/EntityViewPermissionsCall"] = 0x9998; }, v1},
        {"no client world reader", [] { env().component = nullptr; }, v1},
    };
    for (const auto& c : cases) {
        setup2();
        c.make();
        prepared();
        uint64_t id = 9;
        const uint32_t off = (c.want & (1u << CHEST)) == 0 ? CHEST : (c.want & (1u << FACTORY)) == 0 ? FACTORY : ALTAR;
        const KilnResult rc = ask_rc(fake::owner("mod:kinds"), kChest, off, &id);
        CHECK(status_now().screens == c.want && rc == KILN_ERR_UNAVAILABLE && id == 0 && fake::logged("not available") >= 1,
              "entity screens v2: %s -> only that kind off (%#x), a request for it UNAVAILABLE, kiln.log says why", c.name,
              status_now().screens);
    }
}

void es2_server_missing() {
    setup2(false);  // no link
    prepared();
    const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
    for (int i = 0; i < 3; ++i) step();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_SERVER_MISSING) && writes.empty() &&
              setter_calls.empty() && std::strstr(result_of(a)->reason.c_str(), "server"),
          "entity screens v2: no link -> SERVER_MISSING, never a client-only open (nothing written)");
    setup2();
    prepared();
    link_sends = 0;  // the link has no server to ask (an old or vanilla server)
    const uint64_t b = ask(fake::owner("mod:v2"), kChest, CHEST);
    for (int i = 0; i < 3; ++i) step();
    CHECK(asked_server.size() == 1 && ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_SERVER_MISSING) &&
              writes.empty() && setter_calls.empty(),
          "entity screens v2: a link without a server -> SERVER_MISSING, nothing written");
    setup2();
    prepared();
    T()->link(nullptr, nullptr);  // removed
    const uint64_t c = ask(fake::owner("mod:v2"), kChest, CHEST);
    for (int i = 0; i < 2; ++i) step();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_SERVER_MISSING) && asked_server.empty(),
          "entity screens v2: a removed link -> SERVER_MISSING");
    setup2();
    prepared();
    env().call_entity_screen_ask = [](KilnUiEntityScreenAskFn, uint64_t, uint32_t, uint32_t, void*, uint32_t*) { return false; };
    const uint64_t d = ask(fake::owner("mod:v2"), kChest, CHEST);
    for (int i = 0; i < 2; ++i) step();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_SERVER_MISSING) &&
              fake::logged("link to the server faulted") >= 1 && writes.empty(),
          "entity screens v2: a faulting link -> SERVER_MISSING, kiln.log says so");
}

void es2_server_refusals() {
    const uint32_t whys[] = {KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED, KILN_UI_ENTITY_SCREEN_WHY_LOCKED,
                             KILN_UI_ENTITY_SCREEN_WHY_NO_PERMISSION, KILN_UI_ENTITY_SCREEN_WHY_NOT_AN_ALTAR,
                             KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED};
    for (uint32_t why : whys) {
        setup2();
        prepared();
        const uint64_t a = ask(fake::owner("mod:refused"), kChest, CHEST);
        update();  // nothing asked of the game before the server's answer
        CHECK(writes.empty() && setter_calls.empty(), "entity screens v2: the game is not asked before the server");
        ui_frame();
        CHECK(asked_server.size() == 1 && asked_server[0].id == a && asked_server[0].target == kChest &&
                  asked_server[0].screen == CHEST,
              "entity screens v2: the question goes to the server on the UI tick (id, target, kind)");
        CHECK(T()->answer(a, why, "the server's words") == KILN_OK, "entity screens v2: answer -> OK");
        for (int i = 0; i < 3; ++i) step();
        CHECK(ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, why) && result_of(a)->reason == "the server's words" &&
                  writes.empty() && setter_calls.empty(),
              "entity screens v2: the server's refusal %u ends it NOT_OPENED with its words, nothing written", why);
        CHECK(T()->answer(a, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr) == KILN_ERR_NOT_FOUND,
              "entity screens v2: a late answer -> NOT_FOUND");
    }
    setup2();
    prepared();
    const uint64_t b = ask(fake::owner("mod:v2"), kChest, CHEST);
    CHECK(T()->answer(b, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr) == KILN_ERR_NOT_FOUND,
          "entity screens v2: an answer before the question -> NOT_FOUND");
    step();
    CHECK(T()->answer(b, KILN_UI_ENTITY_SCREEN_WHY_TARGET_GONE, nullptr) == KILN_OK &&
              T()->answer(0, 0, nullptr) == KILN_ERR_INVALID_ARGUMENT,
          "entity screens v2: answer(0) -> INVALID_ARGUMENT");
    step();
    step();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) &&
              !result_of(b)->reason.empty(),
          "entity screens v2: a refusal the server cannot send (a v1 reason) is its generic NOT_CONFIRMED");
    setup2();
    prepared();
    const uint64_t c = ask(fake::owner("mod:v2"), kChest, CHEST);
    for (uint32_t i = 0; i < KILN_UI_ENTITY_SCREENS_SERVER_FRAMES + 2; ++i) step();
    CHECK(asked_server.size() == 1 && ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) &&
              std::strstr(result_of(c)->reason.c_str(), "did not answer") && writes.empty(),
          "entity screens v2: no answer in %u UI frames -> NOT_CONFIRMED", KILN_UI_ENTITY_SCREENS_SERVER_FRAMES);
}

// The server says yes; the next update asks the game; a frame; the update after looks; a frame delivers.
void yes_and_open() {
    ui_frame();  // the question
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();    // asked
    ui_frame();
    update();    // looked
    ui_frame();  // delivered
}

void es2_chest() {
    setup2();
    prepared();
    put32(play_mem, kWorkshopAt, 0x5555);
    const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
    yes_and_open();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1 && setter_calls[0].screen == kChestHud &&
              writes.size() == 2 && writes[0].at == kWorkshopAt && writes[1].at == kTargetAt && writes[1].value == kChest &&
              play_mem[kHudAt] == kChestHud,
          "entity screens v2 chest: after the yes, the seam asks for 22 and the look sees both models: OPENED");
    // the entity's inventory is not in this client's world: the game closes the screen
    setup2();
    prepared();
    const uint64_t b = ask(fake::owner("mod:v2"), kNoInv, CHEST);
    yes_and_open();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NO_INVENTORY) && play_mem[kHudAt] == kInGame,
          "entity screens v2 chest: no model of the entity -> NO_INVENTORY (the game went back to its HUD)");
    // the player's own model missing: the same
    setup2();
    inventories.erase(kLocal);
    prepared();
    const uint64_t c = ask(fake::owner("mod:v2"), kChest, CHEST);
    yes_and_open();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NO_INVENTORY),
          "entity screens v2 chest: no model of the player -> NO_INVENTORY");
    // gone from the client's world before the look
    setup2();
    prepared();
    const uint64_t d = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    world.erase(kChest);  // gone from the client's world between the server's yes and the game's update
    update();
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_TARGET_GONE),
          "entity screens v2 chest: the entity gone before the game drew -> TARGET_GONE");
    // another screen took the HUD
    setup2();
    prepared();
    const uint64_t e = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();
    ui_frame();
    play_mem[kHudAt] = 9;  // the player opened the backpack
    update();
    ui_frame();
    CHECK(ended(e, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_REPLACED),
          "entity screens v2 chest: another screen before the look -> REPLACED");
}

void es2_factory() {
    setup2();
    prepared();
    const uint64_t a = ask(fake::owner("mod:v2"), kStationE, FACTORY);
    yes_and_open();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1 && setter_calls[0].screen == kFactoryHud,
          "entity screens v2 factory: in the station's base, its row and both models: OPENED");
    // no base: refused before the game is asked
    setup2();
    in_base = false;
    prepared();
    update();  // the base byte as the game keeps it: the player left the base
    const uint64_t b = ask(fake::owner("mod:v2"), kStationE, FACTORY);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();
    ui_frame();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_IN_STATION_BASE) && writes.empty() &&
              setter_calls.empty(),
          "entity screens v2 factory: the player in no base -> NOT_IN_STATION_BASE before asking the game");
    // in another base (no row): the game leaves HUD 28 up empty; Kiln puts the HUD back
    setup2();
    station_rows.clear();
    prepared();
    const uint64_t c = ask(fake::owner("mod:v2"), kStationE, FACTORY);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();
    ui_frame();
    CHECK(play_mem[kHudAt] == kFactoryHud, "entity screens v2 factory: without a row the game leaves HUD 28 up");
    update();
    ui_frame();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_IN_STATION_BASE) &&
              setter_calls.size() == 2 && setter_calls[1].screen == kInGame && setter_calls[1].play == addr(play_mem) &&
              play_mem[kHudAt] == kInGame,
          "entity screens v2 factory: no row at the look -> the setter with 1 (the game's back), NOT_IN_STATION_BASE");
    // the revert's setter faulting turns it off
    setup2();
    station_rows.clear();
    prepared();
    const uint64_t d = ask(fake::owner("mod:v2"), kStationE, FACTORY);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();
    ui_frame();
    setter_faults = true;
    update();
    ui_frame();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_FAILED) && !entscreens::g_on.load() && status_now().available == 0,
          "entity screens v2 factory: a faulting revert -> FAILED, off for the session");
}

void es2_altar() {
    setup2();
    prepared();
    const uint64_t a = ask(fake::owner("mod:v2"), kAltar, ALTAR);
    yes_and_open();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1 && setter_calls[0].screen == kAltarHud,
          "entity screens v2 altar: HUD 12, the target, its level and base data: OPENED");
    setup2();
    prepared();
    const uint64_t b = ask(fake::owner("mod:v2"), kChest, ALTAR);
    yes_and_open();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_AN_ALTAR) && play_mem[kHudAt] == kInGame,
          "entity screens v2 altar: no altar data -> NOT_AN_ALTAR (the altar UI went back to the HUD)");
}

void es2_local_player_and_order() {
    setup2();
    prepared();
    const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST), b = ask(fake::owner("mod:v2"), 500, NPC);
    ui_frame();
    CHECK(asked_server.size() == 1 && asked_server[0].id == a, "entity screens v2: only the head asks the server");
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update(other_mem, kOther);
    CHECK(writes.empty() && setter_calls.empty(),
          "entity screens v2: after the yes, another entity's update is still never the one asked");
    update();
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED) && !result_of(b), "entity screens v2: first come first asked");
    step();
    update();
    ui_frame();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens v2: the v1 request after it opens without the server");
}

void es2_hosted_cancel_world() {
    // a host answers inside the question (its own server world, in process)
    setup2();
    prepared();
    on_asked = [](const Asked& q) { T()->answer(q.id, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr); };
    const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    update();
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens v2: a host's answer inside the question works");
    on_asked = nullptr;
    // cancelled while the server's answer waits: CANCELLED, a late answer finds nothing
    setup2();
    prepared();
    const KilnOwner ob = fake::owner("mod:v2");
    const uint64_t b = ask(ob, kChest, CHEST);
    ui_frame();
    CHECK(T()->cancel(ob, b) == KILN_OK, "entity screens v2: cancel while the server's answer waits -> OK");
    CHECK(T()->answer(b, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr) == KILN_ERR_NOT_FOUND,
          "entity screens v2: ... and the late answer -> NOT_FOUND");
    for (int i = 0; i < 3; ++i) step();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_CANCELLED) && writes.empty(), "entity screens v2: CANCELLED, nothing written");
    // the world ends while the answer waits
    setup2();
    prepared();
    const uint64_t c = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    fake::client.session += 1;
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    for (int i = 0; i < 3; ++i) step();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_WORLD_CHANGED) && writes.empty(),
          "entity screens v2: a world change while the answer waits -> WORLD_CHANGED, nothing written");
    // a revoked owner's request goes without a call
    setup2();
    prepared();
    const KilnOwner gone = fake::owner("mod:gone2");
    const uint64_t d = ask(gone, kChest, CHEST);
    ui_frame();
    fake::revoke(gone);
    entity_screens_owner_retired(gone);
    CHECK(T()->answer(d, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr) == KILN_ERR_NOT_FOUND,
          "entity screens v2: a retired owner's request is gone (its answer finds nothing)");
    for (int i = 0; i < 3; ++i) step();
    CHECK(!result_of(d) && writes.empty(), "entity screens v2: ... and it goes without a call");
}

// Review (review-es2): the server's yes is a snapshot of the server's state when it checked. It opens only while fresh:
// within KILN_UI_ENTITY_SCREENS_YES_MS of the question; a later yes is dropped, never applied.
void es2_yes_fresh() {
    // a yes that arrives too late: dropped (NOT_CONFIRMED), the game never asked
    setup2();
    prepared();
    const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();  // the question
    fake::clock_ms += KILN_UI_ENTITY_SCREENS_YES_MS + 1;
    T()->answer(a, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr);
    for (int i = 0; i < 3; ++i) step();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) &&
              std::strstr(result_of(a)->reason.c_str(), "late") && writes.empty() && setter_calls.empty(),
          "entity screens v2: a yes later than %u ms after the question -> NOT_CONFIRMED, never applied (%s)",
          KILN_UI_ENTITY_SCREENS_YES_MS, result_of(a) ? result_of(a)->reason.c_str() : "");
    // a yes in time, but the game cannot open it before it goes stale (no HUD to open it in): dropped at the open
    setup2();
    prepared();
    const uint64_t b = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    fake::clock_ms += KILN_UI_ENTITY_SCREENS_YES_MS / 2;
    T()->answer(b, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr);
    play_mem[kHudAt] = kNoUi;
    update();
    CHECK(writes.empty() && !result_of(b), "entity screens v2: a fresh yes waits for a HUD to open it in");
    fake::clock_ms += KILN_UI_ENTITY_SCREENS_YES_MS / 2 + 1;
    play_mem[kHudAt] = kInGame;
    update();
    ui_frame();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_NOT_CONFIRMED) &&
              std::strstr(result_of(b)->reason.c_str(), "expired") && writes.empty() && setter_calls.empty(),
          "entity screens v2: a yes older than %u ms at the open -> NOT_CONFIRMED, nothing written (%s)",
          KILN_UI_ENTITY_SCREENS_YES_MS, result_of(b) ? result_of(b)->reason.c_str() : "");
    // just in time: opens
    setup2();
    prepared();
    const uint64_t c = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    fake::clock_ms += KILN_UI_ENTITY_SCREENS_YES_MS;
    T()->answer(c, KILN_UI_ENTITY_SCREEN_WHY_NONE, nullptr);
    update();
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens v2: a yes opened %u ms after the question opens",
          KILN_UI_ENTITY_SCREENS_YES_MS);
}

// Review (review-es2): at the open the client checks the press rules it sees in its own replicated state too (the offer,
// the lock's permission against the local player's permission bits, a required item not yet used): it opens only when
// the server's yes and its own view agree. A disagreement waits (the client's view may lag the server's) within the
// yes's time and the step's frames, then ends with the client's reason; nothing is written meanwhile.
void es2_client_view() {
    struct Case {
        const char* name;
        std::function<void()> make;
        uint32_t why;
    };
    const Case cases[] = {
        {"not offered now (this client's view)", [] { view_comps[{kClientOfferHash, kChest}][8] = 0; },
         KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED},
        {"no offer this client knows", [] { view_comps.erase({kClientOfferHash, kChest}); },
         KILN_UI_ENTITY_SCREEN_WHY_NOT_OFFERED},
        {"a lock permission the local player lacks", [] { view_lock(kChest)[0x14] = 0x02; local_perms = 0x01; },
         KILN_UI_ENTITY_SCREEN_WHY_NO_PERMISSION},
        {"a required item not used yet", [] { uint32_t i = 77; std::memcpy(view_lock(kChest) + 0x10, &i, 4);
                                             view_comp(kClientLockHash, kChest, 1)[0] = 0; },
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED},
        {"a required item, no lock state this client knows", [] { uint32_t i = 77;
                                                                  std::memcpy(view_lock(kChest) + 0x10, &i, 4); },
         KILN_UI_ENTITY_SCREEN_WHY_LOCKED},
    };
    for (const auto& c : cases) {
        setup2();
        prepared();
        c.make();
        const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
        ui_frame();
        answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
        for (uint32_t i = 0; i < KILN_UI_ENTITY_SCREENS_FRAMES + 2 && !result_of(a); ++i) step();
        CHECK(ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, c.why) && writes.empty() && setter_calls.empty(),
              "entity screens v2 client view: the server's yes but %s -> NOT_OPENED %u, nothing written (%u)", c.name,
              c.why, result_of(a) ? result_of(a)->r.why : 0);
    }
    struct Pass {
        const char* name;
        std::function<void()> make;
    };
    const Pass passes_[] = {
        {"a lock permission the local player has", [] { view_lock(kChest)[0x14] = 0x06; local_perms = 0x07; }},
        {"a required item used", [] { uint32_t i = 77; std::memcpy(view_lock(kChest) + 0x10, &i, 4);
                                      view_comp(kClientLockHash, kChest, 1)[0] = 1; }},
        {"a lock without a permission or an item", [] { view_lock(kChest)[0x19] = 1; }},
    };
    for (const auto& p : passes_) {
        setup2();
        prepared();
        p.make();
        const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
        yes_and_open();
        CHECK(ended(a, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens v2 client view: %s -> OPENED", p.name);
    }
    // the permission is the game's PlayerPermissions(the local player, this client's BasicPlayerInfos)
    setup2();
    prepared();
    view_lock(kChest)[0x14] = 0x02;
    const uint64_t b = ask(fake::owner("mod:v2"), kChest, CHEST);
    yes_and_open();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_OPENED) && !perms_calls.empty() && perms_calls[0].id == kLocal &&
              perms_calls[0].infos == addr(client_infos.data()),
          "entity screens v2 client view: PlayerPermissions(the local player, the client's BasicPlayerInfos)");
    // the client's view catches up within the wait: opens then
    setup2();
    prepared();
    view_comps[{kClientOfferHash, kChest}][8] = 0;
    const uint64_t c = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();
    ui_frame();
    CHECK(!result_of(c) && writes.empty(), "entity screens v2 client view: a disagreement waits, nothing written");
    view_comps[{kClientOfferHash, kChest}][8] = 1;
    update();
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(c, KILN_UI_ENTITY_SCREEN_OPENED), "entity screens v2 client view: the view agreeing later opens it");
    // a faulting PlayerPermissions: FAILED, off for the session
    setup2();
    prepared();
    view_lock(kChest)[0x14] = 0x02;
    perms_faults = true;
    const uint64_t d = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    update();
    ui_frame();
    CHECK(ended(d, KILN_UI_ENTITY_SCREEN_FAILED) && writes.empty() && !entscreens::g_on.load(),
          "entity screens v2 client view: a faulting PlayerPermissions -> FAILED, off for the session");
    // v1 kinds never read the view
    setup2();
    prepared();
    view_comps.clear();
    const uint64_t e = ask(fake::owner("mod:v2"), 500, NPC);
    update();
    ui_frame();
    update();
    ui_frame();
    CHECK(ended(e, KILN_UI_ENTITY_SCREEN_OPENED) && perms_calls.empty(),
          "entity screens v2 client view: an NPC's crafting screen (v1) does not read it");
}

// Client 27054636 (0.2.0-dev.32.6): measured too, with its own values (play.entity +0x20, the player's base byte +0x844,
// the altar level +0x2cb0); each build takes only its own; no ClientInteractionLock there: a lock that needs an item
// refuses without a lookup.
void es_builds() {
    setup2();
    image_sha = kMeasuredNew;
    fake::constants["ui/entity_screens.entity"] = 0x20;
    fake::constants["ui/entity_chest.entity"] = 0x20;
    fake::constants["ui/entity_factory.base_valid"] = 0x844;
    fake::constants["ui/entity_altar.level"] = 0x2cb0;
    prepared();
    CHECK(status_now().available == 1 &&
              status_now().screens == ((1u << NPC) | (1u << STATION) | (1u << CHEST) | (1u << FACTORY) | (1u << ALTAR)),
          "entity screens builds: client 27054636 with its own measured values: every kind (%#x '%s')",
          status_now().screens, status_now().reason);
    struct Case {
        const char* name;
        const char* constant;
        int64_t other;  // 26430625's value
        uint32_t want;
    };
    const uint32_t v1 = (1u << NPC) | (1u << STATION), all = v1 | (1u << CHEST) | (1u << FACTORY) | (1u << ALTAR);
    const Case cases[] = {
        {"27054636 with 26430625's chest entity field", "ui/entity_chest.entity", 0x18, all & ~((1u << CHEST) | (1u << FACTORY))},
        {"27054636 with 26430625's base byte", "ui/entity_factory.base_valid", 0x83c, all & ~(1u << FACTORY)},
        {"27054636 with 26430625's altar level", "ui/entity_altar.level", 0x2cac, all & ~(1u << ALTAR)},
    };
    for (const auto& c : cases) {
        setup2();
        image_sha = kMeasuredNew;
        fake::constants["ui/entity_screens.entity"] = 0x20;
        fake::constants["ui/entity_chest.entity"] = 0x20;
        fake::constants["ui/entity_factory.base_valid"] = 0x844;
        fake::constants["ui/entity_altar.level"] = 0x2cb0;
        fake::constants[c.constant] = c.other;
        prepared();
        CHECK(status_now().screens == c.want, "entity screens builds: %s -> only that kind off (%#x)", c.name,
              status_now().screens);
    }
    setup();
    image_sha = kMeasuredNew;  // 26430625's play.entity on 27054636: v1 refuses, the row off
    const KilnUiEntityScreenStatus s = status_now();
    CHECK(s.available == 0 && std::strstr(s.reason, "ui/entity_screens.entity"),
          "entity screens builds: 27054636 with 26430625's play.entity field -> unavailable ('%s')", s.reason);
    setup();
    image_sha = kMeasuredNew;
    fake::constants["ui/entity_screens.entity"] = 0x20;
    entity_screens_boot();
    CHECK(fake::rows_off.empty(), "entity screens builds: at boot client 27054636 stays on");
    // no ClientInteractionLock on 27054636: a lock that needs an item stays closed, and nothing looks it up
    setup2();
    image_sha = kMeasuredNew;
    kEntityAt = 0x20;  // the fake game's play data in 27054636's layout
    put32(play_mem, 0x18, 0);
    put32(play_mem, kEntityAt, kLocal);
    put32(other_mem, 0x18, 0);
    put32(other_mem, kEntityAt, kOther);
    fake::constants["ui/entity_screens.entity"] = 0x20;
    fake::constants["ui/entity_chest.entity"] = 0x20;
    fake::constants["ui/entity_factory.base_valid"] = 0x844;
    fake::constants["ui/entity_altar.level"] = 0x2cb0;
    prepared();
    uint32_t item = 77;
    std::memcpy(view_lock(kChest) + 0x10, &item, 4);
    view_comp(kClientLockHash, kChest, 1)[0] = 1;  // were it there: used
    bool looked = false;
    static bool* looked_at = nullptr;
    looked_at = &looked;
    const auto component_before = env().component;
    static uintptr_t (*inner)(uintptr_t, uint32_t, uint32_t) = nullptr;
    inner = component_before;
    env().component = [](uintptr_t w, uint32_t hash, uint32_t e) -> uintptr_t {
        if (hash == kClientLockHash) *looked_at = true;
        return inner(w, hash, e);
    };
    const uint64_t a = ask(fake::owner("mod:v2"), kChest, CHEST);
    ui_frame();
    answer_head(KILN_UI_ENTITY_SCREEN_WHY_NONE);
    for (uint32_t i = 0; i < KILN_UI_ENTITY_SCREENS_FRAMES + 2 && !result_of(a); ++i) step();
    CHECK(ended(a, KILN_UI_ENTITY_SCREEN_NOT_OPENED, KILN_UI_ENTITY_SCREEN_WHY_LOCKED) && !looked && writes.empty() &&
              setter_calls.empty() && fake::logged("no client state of a lock's item") >= 1,
          "entity screens builds: on 27054636 a lock that needs an item stays closed (LOCKED), no ClientInteractionLock "
          "lookup, nothing written (why %u, looked %d, logged %zu)", result_of(a) ? result_of(a)->r.why : 0, looked,
          fake::logged("no client state of a lock's item"));
    env().component = component_before;
    // and a chest without such a lock opens there, read with 27054636's play.entity
    setup2();
    image_sha = kMeasuredNew;
    kEntityAt = 0x20;
    put32(play_mem, 0x18, 0);
    put32(play_mem, kEntityAt, kLocal);
    put32(other_mem, 0x18, 0);
    put32(other_mem, kEntityAt, kOther);
    fake::constants["ui/entity_screens.entity"] = 0x20;
    fake::constants["ui/entity_chest.entity"] = 0x20;
    fake::constants["ui/entity_factory.base_valid"] = 0x844;
    fake::constants["ui/entity_altar.level"] = 0x2cb0;
    prepared();
    const uint64_t b = ask(fake::owner("mod:v2"), kChest, CHEST);
    yes_and_open();
    CHECK(ended(b, KILN_UI_ENTITY_SCREEN_OPENED) && setter_calls.size() == 1 && setter_calls[0].screen == kChestHud &&
              play_mem[kHudAt] == kChestHud,
          "entity screens builds: on 27054636 a chest without an item lock opens after the yes (OPENED)");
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
    estest::es2_table_and_kinds();
    estest::es2_server_missing();
    estest::es2_server_refusals();
    estest::es2_chest();
    estest::es2_factory();
    estest::es2_altar();
    estest::es2_local_player_and_order();
    estest::es2_hosted_cancel_world();
    estest::es2_yes_fresh();
    estest::es2_client_view();
    estest::es_builds();
    estest::v2_world = false;
    if (estest::write_before) env().write = estest::write_before;  // the shared fake's write for the tests after these
}
