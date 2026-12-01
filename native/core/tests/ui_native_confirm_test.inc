// SPDX-License-Identifier: MIT
// kiln.ui.confirm (ui_native_confirm.cpp) on fakes (EMBER #14c step 2): the game's confirmation renderer is a scripted
// fake behind the entry hook's detour, the UI frame is the mid hook at the insertion point, the post-frame UI tick is
// kiln.ui's (fake) subscribe_ui_tick. Pending, yes, no and back; one question at a time in order; the 64-question
// bound; the game's own confirmations defer Kiln's; cancel of a waiting and of a showing question; owner revocation; a
// fault of the renderer; exactly one done() per question, outside the drawing; the unavailable paths.
// (std::function: <functional> at the top of ui_values_test.cpp; this file is included inside a namespace)
namespace cftest {

constexpr const char* kMeasured = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77";
constexpr const char* kRendererLabel = "ui.confirm/ConfirmRenderer";
constexpr const char* kInsertLabel = "ui.confirm/GameUiFrameInsert";

alignas(16) uint8_t renderer_code[16], insert_code[16];  // the two hook sites' stand-ins
alignas(16) uint8_t frame_context[0x40];
uintptr_t ui_app = 0;  // the game's UiApp global: the frame context while a UI frame runs, else 0
std::string image_sha;
bool verified = true;  // the running build has a verified build record (env().build_verified)
std::set<std::string> open;
bool ticks_ok = true;
int tick_subscriptions = 0;
void (*tick_fn)(uint64_t, void*) = nullptr;
void* tick_user = nullptr;
uint64_t ui_frames = 0;
bool renderer_faults = false;
int kiln_calls = 0;              // Kiln's calls of the renderer (call_confirm)
bool in_mid = false, in_renderer = false, vanilla_now = false, regs_kept = true;

struct Drawn {
    bool vanilla;
    std::string title, body, yes, no;
    const char* title_p;
    uint64_t title_n, title_fnv;
};
std::vector<Drawn> drawn;
struct Answer {
    bool keep = true;
    uint8_t answer = 0;
};
std::deque<Answer> answers;     // what Kiln's next draws return (none left: the question stays open)
std::function<void()> during;   // runs inside Kiln's next draw (another thread acting while the renderer runs)

struct Got {
    uint64_t id;
    uint32_t status;
    std::string reason;
    bool in_renderer, in_mid;
    void* user;
};
std::vector<Got> got;
std::function<void(const KilnUiConfirmResult*)> on_got;  // extra work inside the next done()

using RendererFn = bool (*)(uint8_t*, const text::GameText*, const text::GameText*, const text::GameText*,
                            const text::GameText*);

std::string str(const text::GameText* t) { return std::string(t->p, t->n); }

bool fake_renderer(uint8_t* answer, const text::GameText* t, const text::GameText* b, const text::GameText* y,
                   const text::GameText* n) {
    drawn.push_back({vanilla_now, str(t), str(b), str(y), str(n), t->p, t->n, t->fnv});
    if (vanilla_now) return true;
    in_renderer = true;
    if (during) {
        auto f = std::move(during);
        during = nullptr;
        f();
    }
    in_renderer = false;
    if (answers.empty()) return true;
    const Answer a = answers.front();
    answers.pop_front();
    if (!a.keep) *answer = a.answer;
    return a.keep;
}

// The detour kiln.hooks would run for a call of the renderer's entry (Kiln's own calls go through it too).
RendererFn entry() {
    for (const auto& r : fake::raws)
        if (r.label == kRendererLabel) return reinterpret_cast<RendererFn>(r.fn);
    return nullptr;
}

// The game draws one of its own confirmations (through the hooked entry).
void vanilla() {
    vanilla_now = true;
    uint8_t a = 0;
    const text::GameText g{"Respec?", 7, 1};
    if (RendererFn h = entry()) h(&a, &g, &g, &g, &g);
    vanilla_now = false;
}

// One game UI frame reaching the insertion point, then the post-frame UI tick.
void draw_point() {
    KilnRegisters r{};
    r.rip = 0xF00D;
    r.rcx = 0x1234;
    r.rax = 0x55;
    const KilnRegisters before = r;
    if (KilnMidFn m = mid_at(kInsertLabel)) {
        in_mid = true;
        m(&r, nullptr);
        in_mid = false;
    }
    regs_kept &= std::memcmp(&r, &before, sizeof r) == 0;
}
void tick() {
    if (tick_fn) tick_fn(++ui_frames, tick_user);
}
void ui_frame() {
    draw_point();
    tick();
}
std::string last_title() { return drawn.empty() ? std::string() : drawn.back().title; }
size_t kiln_draws() {
    size_t n = 0;
    for (const auto& d : drawn) n += !d.vanilla;
    return n;
}

void KILN_CALL on_done(const KilnUiConfirmResult* r, void* user) {
    got.push_back({r->id, r->status, r->reason, in_renderer, in_mid, user});
    if (on_got) {
        auto f = std::move(on_got);
        on_got = nullptr;
        f(r);
    }
}
void KILN_CALL throwing_done(const KilnUiConfirmResult* r, void* user) {
    on_done(r, user);
    throw std::runtime_error("a mod's done callback bug");
}

const KilnUiConfirmApi* T() { return confirm_table(); }

KilnStr S(const char* s) { return KilnStr{s, s ? std::strlen(s) : 0}; }

KilnResult ask_rc(KilnOwner o, const char* title, uint64_t* id, const char* body = "Body", const char* yes = "Yes",
                  const char* no = "No", void* user = nullptr, KilnUiConfirmDoneFn fn = &on_done) {
    return T()->request(o, S(title), S(body), S(yes), S(no), fn, user, id);
}
uint64_t ask(KilnOwner o, const char* title, void* user = nullptr) {
    uint64_t id = 0;
    return ask_rc(o, title, &id, "Body", "Yes", "No", user) == KILN_OK ? id : 0;
}

KilnUiConfirmStatus status_now() {
    KilnUiConfirmStatus s{};
    s.size = sizeof s;
    T()->status(&s);
    return s;
}

const Got* result_of(uint64_t id) {
    const Got* found = nullptr;
    for (const auto& g : got)
        if (g.id == id) found = &g;
    return found;
}
size_t results_of(uint64_t id) {
    size_t n = 0;
    for (const auto& g : got) n += g.id == id;
    return n;
}

void setup() {
    fake::reset();
    confirm_reset_for_tests();
    std::memset(renderer_code, 0xCC, sizeof renderer_code);
    std::memset(insert_code, 0x90, sizeof insert_code);
    ui_app = addr(frame_context);
    fake::symbols = {{"ui/ConfirmRenderer", addr(renderer_code)}, {"ui/ConfirmFrameInsert", addr(insert_code)},
                     {"ui/ConfirmUiApp", addr(&ui_app)}};
    fake::rows.insert("ui.confirm");
    open = {"ui.confirm"};
    image_sha = kMeasured;
    verified = true;
    ticks_ok = true;
    tick_subscriptions = 0;
    tick_fn = nullptr;
    tick_user = nullptr;
    renderer_faults = false;
    kiln_calls = 0;
    in_mid = in_renderer = vanilla_now = false;
    regs_kept = true;
    drawn.clear();
    answers.clear();
    during = nullptr;
    got.clear();
    on_got = nullptr;
    Env& e = env();
    e.feature_open = [](const char* n) { return open.count(n) != 0; };
    e.image_is = [](const char* sha) { return sha && image_sha == sha; };
    e.build_verified = [] { return verified; };
    e.subscribe_ui_tick = [](void (*fn)(uint64_t, void*), void* user) {
        ++tick_subscriptions;
        if (!ticks_ok) return false;
        tick_fn = fn;
        tick_user = user;
        return true;
    };
    e.call_confirm = [](uintptr_t fn, uint8_t* a, const text::GameText* t, const text::GameText* b,
                        const text::GameText* y, const text::GameText* n, bool* keep) {
        ++kiln_calls;
        if (fn != addr(renderer_code) || renderer_faults) return false;
        RendererFn h = entry();
        *keep = h ? h(a, t, b, y, n) : fake_renderer(a, t, b, y, n);
        return true;
    };
    e.call_confirm_done = [](KilnUiConfirmDoneFn fn, const KilnUiConfirmResult* r, void* user) {
        try {
            fn(r, user);
            return true;
        } catch (...) {
            return false;
        }
    };
}

// First use schedules; the post-frame tick installs, then one empty frame establishes observed vanilla history.
bool prepared() {
    const KilnUiConfirmStatus s = status_now();
    tick();
    confirm::g_next = &fake_renderer;
    ui_frame();
    return s.available == 1 && confirm::g_on.load();
}

// ---------------------------------------------------------------------------------------------------------------------

void confirm_table_and_install() {
    setup();
    CHECK(T()->header.size == sizeof(KilnUiConfirmApi) && T()->header.version == KILN_UI_CONFIRM_VERSION &&
              T()->status && T()->request && T()->cancel,
          "confirm: an independent table {%u, %u} with status, request and cancel", T()->header.size,
          T()->header.version);
    CHECK(fake::raws.empty() && fake::mids.empty() && tick_subscriptions == 0,
          "confirm: nothing is hooked or subscribed before the first status or request");
    CHECK(T()->status(nullptr) == KILN_ERR_INVALID_ARGUMENT, "confirm: status without a record -> INVALID_ARGUMENT");
    KilnUiConfirmStatus small{};
    small.size = sizeof small - 1;
    CHECK(T()->status(&small) == KILN_ERR_INVALID_ARGUMENT && fake::raws.empty(),
          "confirm: a status record smaller than v1 -> INVALID_ARGUMENT, nothing hooked");
    KilnUiConfirmStatus s{};
    s.size = sizeof s;
    std::memset(s.reason, 'x', sizeof s.reason);
    s.size = sizeof s;
    CHECK(T()->status(&s) == KILN_OK && s.available == 1 && s.reason[0] == 0 && s.waiting == 0 && s.showing == 0,
          "confirm: on the measured build with every symbol: available, no reason (%u '%.40s')", s.available, s.reason);
    CHECK(fake::raws.empty() && fake::mids.empty() && tick_subscriptions == 1,
          "confirm: first status schedules installation without patching on the caller");
    tick();
    size_t raw_on = 0, mid_on = 0;
    for (const auto& r : fake::raws) raw_on += r.target == addr(renderer_code) && r.label == kRendererLabel;
    for (const auto& m : fake::mids) mid_on += m.target == addr(insert_code) && m.label == kInsertLabel;
    CHECK(raw_on == 1 && mid_on == 1 && fake::raws.size() == 1 && fake::mids.size() == 1 && tick_subscriptions == 1,
          "confirm: one entry hook on the renderer, one mid hook at the UI frame's insertion point, one UI tick "
          "(%zu raws, %zu mids, %d ticks)", fake::raws.size(), fake::mids.size(), tick_subscriptions);
    status_now();
    uint64_t id = 0;
    ask_rc(fake::owner("mod:install"), "Q", &id);
    CHECK(fake::raws.size() == 1 && fake::mids.size() == 1 && tick_subscriptions == 1 && fake::writes == 0,
          "confirm: later calls install nothing again and write no game memory");
}

void confirm_install_on_ui_tick() {
    setup();
    const KilnOwner o = fake::owner("mod:worker-install");
    uint64_t id = 0;
    bool available = false;
    std::thread first([&] {
        available = status_now().available != 0;
        id = ask(o, "Worker question");
    });
    first.join();
    CHECK(available && id != 0 && fake::raws.empty() && fake::mids.empty() && tick_subscriptions == 1,
          "confirm lazy install: worker status/request queue work but never patch game code");
    tick();  // the first post-frame UI tick is the safe installation point
    confirm::g_next = &fake_renderer;
    CHECK(fake::raws.size() == 1 && fake::mids.size() == 1 && got.empty(),
          "confirm lazy install: the post-frame UI tick installs once without answering queued questions");
    ui_frame();
    CHECK(kiln_draws() == 0, "confirm lazy install: defer the first observed frame (previous vanilla calls were unobserved)");
    ui_frame();
    CHECK(kiln_draws() == 1 && last_title() == "Worker question",
          "confirm lazy install: after a fully observed previous frame the queued question draws");
}

void confirm_install_publication() {
    setup();
    // The chain publishes its entry before hook_raw returns, after writing *original. A worker doing the first status
    // can therefore race a vanilla UI call before ensure() regains control.
    const auto saved_hook_raw = env().hook_raw;
    env().hook_raw = [](uintptr_t, const char*, int32_t, void* fn, void** original) -> KilnResult {
        *original = reinterpret_cast<void*>(&fake_renderer);
        const bool published = confirm::g_next == &fake_renderer;
        CHECK(published, "confirm install: the continuation is usable as soon as the entry is published");
        if (published) {
            uint8_t a = 0;
            const text::GameText t{"Vanilla", 7, 1};
            reinterpret_cast<RendererFn>(fn)(&a, &t, &t, &t, &t);
        }
        return KILN_OK;
    };
    std::thread first([] { status_now(); });
    first.join();
    tick();  // the chain's publication can be observed before the post-frame install call returns too
    env().hook_raw = saved_hook_raw;
    CHECK(confirm::g_vanilla.load() == 1, "confirm install: a call racing first status forwards and counts vanilla");
}

void confirm_arguments() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:args");
    uint64_t id = 77;
    CHECK(T()->request(o, S("T"), S("B"), S("Y"), S("N"), &on_done, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT,
          "confirm args: no id out -> INVALID_ARGUMENT");
    CHECK(ask_rc(0, "T", &id) == KILN_ERR_INVALID_ARGUMENT && id == 0, "confirm args: owner 0 -> INVALID_ARGUMENT, id 0");
    id = 77;
    CHECK(T()->request(o, S("T"), S("B"), S("Y"), S("N"), nullptr, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "confirm args: no done -> INVALID_ARGUMENT, id 0");
    CHECK(ask_rc(o, "T", &id, "B", "", "No") == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "confirm args: an empty yes -> INVALID_ARGUMENT");
    CHECK(ask_rc(o, "T", &id, "B", "Yes", "") == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "confirm args: an empty no -> INVALID_ARGUMENT");
    CHECK(ask_rc(o, "Bad \xff byte", &id) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "confirm args: a title that is not UTF-8 -> INVALID_ARGUMENT");
    CHECK(T()->request(o, KilnStr{"a\0b", 3}, S("B"), S("Y"), S("N"), &on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT,
          "confirm args: a NUL inside a text -> INVALID_ARGUMENT");
    CHECK(T()->request(o, S("T"), KilnStr{nullptr, 3}, S("Y"), S("N"), &on_done, nullptr, &id) == KILN_ERR_INVALID_ARGUMENT,
          "confirm args: a text without bytes but a length -> INVALID_ARGUMENT");
    const std::string too_long(KILN_UI_CONFIRM_TEXT + 1, 'a'), longest(KILN_UI_CONFIRM_TEXT, 'b');
    CHECK(ask_rc(o, "T", &id, too_long.c_str()) == KILN_ERR_INVALID_ARGUMENT && id == 0,
          "confirm args: a body over %u bytes -> INVALID_ARGUMENT", KILN_UI_CONFIRM_TEXT);
    CHECK(ask_rc(o, "T", &id, longest.c_str()) == KILN_OK && id != 0, "confirm args: a body of %u bytes is taken",
          KILN_UI_CONFIRM_TEXT);
    const uint64_t first = id;
    CHECK(T()->request(o, KilnStr{nullptr, 0}, KilnStr{nullptr, 0}, S("Y"), S("N"), &on_done, nullptr, &id) == KILN_OK &&
              id != 0 && id != first,
          "confirm args: an empty title and body are taken; ids differ");
    const KilnOwner gone = fake::owner("mod:gone");
    fake::revoke(gone);
    CHECK(ask_rc(gone, "T", &id) == KILN_ERR_REVOKED && id == 0, "confirm args: a retired owner -> REVOKED, id 0");
    for (int i = 0; i < 4; ++i) tick();
    CHECK(got.empty(), "confirm args: a refused request never calls done (%zu calls)", got.size());
}

void confirm_unavailable() {
    struct Case {
        const char* name;
        std::function<void()> make;
        const char* reason_part;
        bool row_off;
    };
    const Case cases[] = {
        {"a dedicated server", [] { fake::client_side = false; }, "server", false},
        {"a build without a verified record", [] { verified = false; }, "verified", true},
        {"the feature did not resolve", [] { open.clear(); }, "ui.confirm", true},
        {"a symbol is missing", [] { fake::symbols.erase("ui/ConfirmFrameInsert"); }, "ConfirmFrameInsert", true},
        {"the capability row is off", [] { fake::rows.erase("ui.confirm"); }, "ui.confirm", false},
    };
    for (const auto& c : cases) {
        setup();
        c.make();
        const KilnOwner o = fake::owner("mod:unavailable");
        const KilnUiConfirmStatus s = status_now();
        uint64_t id = 9;
        const KilnResult rc = ask_rc(o, "T", &id);
        for (int i = 0; i < 3; ++i) ui_frame();
        const bool row = std::find(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.confirm")) !=
                         fake::rows_off.end();
        CHECK(s.available == 0 && std::strstr(s.reason, c.reason_part) && rc == KILN_ERR_UNAVAILABLE && id == 0 &&
                  got.empty() && kiln_calls == 0 && row == c.row_off,
              "confirm unavailable: %s -> status 0 ('%s'), request UNAVAILABLE with id 0, no done, nothing drawn, row "
              "off %d",
              c.name, s.reason, row);
    }
    // the build's sha alone never decides any more: a verified record does (and its holds, through the row)
    setup();
    image_sha = std::string(64, '0');
    {
        const KilnUiConfirmStatus v = status_now();
        CHECK(v.available == 1 && fake::rows_off.empty(),
              "confirm: another client build with a verified record is available (%u '%.40s')", v.available, v.reason);
    }
    setup();
    verified = false;
    confirm_boot();
    CHECK(std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.confirm")) == 1 && fake::raws.empty(),
          "confirm unavailable: at boot a build without a verified record turns the row off, nothing hooked");
    setup();
    image_sha = std::string(64, '1');
    confirm_boot();
    CHECK(fake::rows_off.empty() && fake::raws.empty(),
          "confirm unavailable: at boot a verified build stays on, whatever its sha (client 27054636 too)");
    // kiln.ui publishes its UI tick after the core started: not there yet is no verdict, the next call tries again
    setup();
    ticks_ok = false;
    KilnUiConfirmStatus s = status_now();
    const bool before = s.available == 0 && std::strstr(s.reason, "UI tick") && fake::raws.empty() && fake::mids.empty();
    ticks_ok = true;
    s = status_now();
    tick();
    CHECK(before && s.available == 1 && tick_subscriptions == 2 && fake::raws.size() == 1,
          "confirm unavailable: without kiln.ui's UI tick nothing is hooked; once it is there the next tick installs");
    setup();
    fake::hook_result = KILN_ERR_UNAVAILABLE;
    const KilnOwner o = fake::owner("mod:install-refused");
    const uint64_t queued = ask(o, "Before install");
    CHECK(queued != 0 && got.empty() && fake::raws.empty(),
          "confirm unavailable: a question can queue before the deferred install");
    tick();
    uint64_t id = 9;
    CHECK(status_now().available == 0 && result_of(queued) &&
              result_of(queued)->status == KILN_UI_CONFIRM_UNAVAILABLE &&
              std::strstr(result_of(queued)->reason.c_str(), "hook") &&
              ask_rc(o, "After refusal", &id) == KILN_ERR_UNAVAILABLE && id == 0 && kiln_calls == 0,
          "confirm unavailable: a refused deferred install ends queued requests UNAVAILABLE once, later calls refuse");
    tick();
    CHECK(results_of(queued) == 1, "confirm unavailable: deferred install refusal is delivered exactly once");
}

void confirm_yes_no_back() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:answers");
    uint64_t a = 0;
    CHECK(ask_rc(o, "Delete the chest?", &a, "It holds 12 items.", "Delete", "Keep") == KILN_OK && a != 0,
          "confirm: a question is queued with an id");
    KilnUiConfirmStatus s = status_now();
    CHECK(s.waiting == 1 && s.showing == 0 && kiln_draws() == 0, "confirm: it waits until a UI frame draws it");
    ui_frame();
    s = status_now();
    CHECK(kiln_draws() == 1 && last_title() == "Delete the chest?" && drawn[0].body == "It holds 12 items." &&
              !drawn.empty() && drawn[0].yes == "Delete" && drawn[0].no == "Keep" && s.waiting == 0 && s.showing == 1 && got.empty(),
          "confirm: the UI frame draws it with its four texts; pending: no done");
    answers.push_back({false, 1});
    draw_point();
    CHECK(kiln_draws() == 2 && got.empty(), "confirm: the player's yes is not delivered inside the UI frame");
    tick();
    const Got* r = result_of(a);
    CHECK(r && r->status == KILN_UI_CONFIRM_YES && r->reason.empty() && !r->in_renderer && !r->in_mid && got.size() == 1,
          "confirm: yes (answer 1) -> YES after the frame, outside the drawing, no reason");
    for (int i = 0; i < 3; ++i) ui_frame();
    s = status_now();
    CHECK(kiln_draws() == 2 && results_of(a) == 1 && s.showing == 0, "confirm: a finished question is not drawn again; "
                                                                     "one done()");
    uint64_t b = ask(o, "Sell?");
    ui_frame();
    answers.push_back({false, 0});
    ui_frame();
    CHECK(result_of(b) && result_of(b)->status == KILN_UI_CONFIRM_NO, "confirm: the second button (answer 0) -> NO");
    uint64_t c = ask(o, "Leave?");
    ui_frame();
    answers.push_back({false, 0});  // the game's back/close: answer 0, finished
    ui_frame();
    CHECK(result_of(c) && result_of(c)->status == KILN_UI_CONFIRM_NO, "confirm: the game's back or close -> NO");
    uint64_t d = ask(o, "Odd?");
    ui_frame();
    answers.push_back({false, 7});
    ui_frame();
    CHECK(result_of(d) && result_of(d)->status == KILN_UI_CONFIRM_NO, "confirm: an answer byte other than 1 -> NO");
    CHECK(regs_kept, "confirm: the mid hook leaves every register as it found it");
}

void confirm_fifo() {
    setup();
    prepared();
    const KilnOwner x = fake::owner("mod:x"), y = fake::owner("mod:y");
    const uint64_t a1 = ask(x, "A1"), b1 = ask(y, "B1"), a2 = ask(x, "A2");
    ui_frame();
    CHECK(kiln_draws() == 1 && last_title() == "A1", "confirm order: one question at a time, the first first");
    answers.push_back({false, 1});
    ui_frame();
    CHECK(kiln_draws() == 2 && last_title() == "A1", "confirm order: the frame its answer came draws no other");
    ui_frame();
    CHECK(kiln_draws() == 3 && last_title() == "B1", "confirm order: the next frame draws the next (another mod's)");
    answers.push_back({false, 0});
    ui_frame();
    ui_frame();
    answers.push_back({false, 1});
    ui_frame();
    CHECK(got.size() == 3 && got[0].id == a1 && got[0].status == KILN_UI_CONFIRM_YES && got[1].id == b1 &&
              got[1].status == KILN_UI_CONFIRM_NO && got[2].id == a2 && got[2].status == KILN_UI_CONFIRM_YES,
          "confirm order: the answers come in the questions' order, each to its own question");
}

void confirm_bound() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:many");
    char title[32];
    int ok = 0;
    for (uint32_t i = 0; i < KILN_UI_CONFIRM_WAITING; ++i) {
        std::snprintf(title, sizeof title, "Q%u", i);
        ok += ask(o, title) != 0;
    }
    const auto charged = text::usage("mod:many").charged;
    uint64_t id = 5;
    int marker = 0;
    const KilnResult rc = ask_rc(o, "One too many", &id, "Body", "Yes", "No", &marker);
    KilnUiConfirmStatus s = status_now();
    CHECK(ok == int(KILN_UI_CONFIRM_WAITING) && rc == KILN_ERR_BUFFER_TOO_SMALL && id == 0 && s.waiting == 64 &&
              text::usage("mod:many").charged == charged,
          "confirm bound: %u wait; the next is refused at once (BUFFER_TOO_SMALL, id 0), its text never charged",
          KILN_UI_CONFIRM_WAITING);
    ui_frame();
    s = status_now();
    CHECK(s.waiting == 63 && s.showing == 1 && ask(o, "Room again") != 0 && ask(o, "No room") == 0,
          "confirm bound: the one shown does not count: one more fits, then the bound holds again");
    for (int i = 0; i < 3; ++i) ui_frame();
    bool refused_called = false;
    for (const auto& g : got) refused_called |= g.user == &marker;
    CHECK(!refused_called, "confirm bound: a refused question never calls done");
}

void confirm_vanilla() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:vanilla");
    const uint64_t a = ask(o, "Mine");
    vanilla();
    ui_frame();
    CHECK(kiln_draws() == 0 && drawn.size() == 1 && !drawn.empty() && drawn[0].vanilla,
          "confirm vanilla: the game drew its own confirmation this frame: Kiln's waits");
    ui_frame();
    CHECK(kiln_draws() == 0, "confirm vanilla: ... and the frame after it too");
    KilnUiConfirmStatus s = status_now();
    CHECK(s.showing == 0 && results_of(a) == 0, "confirm vanilla: a deferred question is still pending, not shown");
    ui_frame();
    CHECK(kiln_draws() == 1, "confirm vanilla: two frames without the game's, Kiln's draws");
    ui_frame();
    CHECK(kiln_draws() == 2, "confirm vanilla: Kiln's own call of the renderer is not counted as the game's");
    vanilla();
    ui_frame();
    ui_frame();
    CHECK(kiln_draws() == 2, "confirm vanilla: the game's confirmation over a showing question stops Kiln's for two frames");
    answers.push_back({false, 1});
    ui_frame();
    CHECK(kiln_draws() == 3 && results_of(a) == 1 && result_of(a)->status == KILN_UI_CONFIRM_YES,
          "confirm vanilla: it comes back after and is answered once");
}

void confirm_reentry_and_exception() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:reentry");
    ask(o, "Outer");
    during = [] {
        draw_point();  // a nested frame must not draw the same fixed window again or clear the outer call's flag
        vanilla();     // still inside Kiln's renderer call: not a vanilla confirmation to defer against
    };
    ui_frame();
    CHECK(kiln_calls == 1 && confirm::g_vanilla.load() == 0 && !confirm::t_kiln_call,
          "confirm reentry: one draw, nested entry calls stay excluded, thread flag restored");
    ui_frame();
    CHECK(kiln_calls == 2, "confirm reentry: the next frame is not falsely deferred");

    setup();
    prepared();
    const KilnOwner fault_owner = fake::owner("mod:exception");
    const uint64_t a = ask(fault_owner, "A"), b = ask(fault_owner, "B");
    const auto saved_call = env().call_confirm;
    env().call_confirm = [](uintptr_t, uint8_t*, const text::GameText*, const text::GameText*, const text::GameText*,
                            const text::GameText*, bool*) -> bool { throw std::runtime_error("renderer exception"); };
    bool escaped = false;
    try { draw_point(); } catch (...) { escaped = true; }
    in_mid = false;
    env().call_confirm = saved_call;
    tick();
    CHECK(!escaped && !confirm::t_kiln_call && !confirm::g_on.load() && result_of(a) && result_of(b) &&
              result_of(a)->status == KILN_UI_CONFIRM_FAILED && result_of(b)->status == KILN_UI_CONFIRM_FAILED,
          "confirm exception: frame continues, thread flag restored, every question FAILED and feature off");
}

void confirm_cancel() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:cancel"), other = fake::owner("mod:other");
    const uint64_t a = ask(o, "A"), b = ask(o, "B");
    CHECK(T()->cancel(o, b) == KILN_OK && got.empty(), "confirm cancel: a waiting question -> OK, done after the frame");
    ui_frame();
    CHECK(result_of(b) && result_of(b)->status == KILN_UI_CONFIRM_CANCELLED && !result_of(b)->reason.empty(),
          "confirm cancel: a waiting question ends CANCELLED with a reason ('%s')", result_of(b) ? result_of(b)->reason.c_str() : "");
    CHECK(kiln_draws() == 1 && last_title() == "A", "confirm cancel: the cancelled question is never drawn");
    CHECK(T()->cancel(other, a) == KILN_ERR_NOT_FOUND, "confirm cancel: another owner's question -> NOT_FOUND");
    CHECK(T()->cancel(0, a) == KILN_ERR_INVALID_ARGUMENT && T()->cancel(o, 0) == KILN_ERR_INVALID_ARGUMENT,
          "confirm cancel: owner or id 0 -> INVALID_ARGUMENT");
    CHECK(T()->cancel(o, 999999) == KILN_ERR_NOT_FOUND, "confirm cancel: an unknown id -> NOT_FOUND");
    ui_frame();
    CHECK(kiln_draws() == 2, "confirm cancel: another owner's cancel left it showing");
    CHECK(T()->cancel(o, a) == KILN_OK, "confirm cancel: a showing question -> OK");
    ui_frame();
    CHECK(kiln_draws() == 2 && result_of(a) && result_of(a)->status == KILN_UI_CONFIRM_CANCELLED && results_of(a) == 1,
          "confirm cancel: a showing question is not drawn again and ends CANCELLED once");
    CHECK(T()->cancel(o, a) == KILN_ERR_NOT_FOUND, "confirm cancel: a second cancel -> NOT_FOUND");
    // another thread cancels while the renderer runs, and the player's answer comes in that same call
    const uint64_t c = ask(o, "C");
    ui_frame();
    during = [&] { T()->cancel(o, c); };
    answers.push_back({false, 1});
    ui_frame();
    ui_frame();
    CHECK(results_of(c) == 1 && result_of(c)->status == KILN_UI_CONFIRM_CANCELLED,
          "confirm cancel: cancelled during its draw: one done, CANCELLED (the answer of that draw is dropped)");
    // answered, its done not delivered yet: the cancel is too late
    const uint64_t d = ask(o, "D");
    ui_frame();
    answers.push_back({false, 0});
    draw_point();
    CHECK(T()->cancel(o, d) == KILN_ERR_NOT_FOUND, "confirm cancel: after the answer (done on its way) -> NOT_FOUND");
    tick();
    tick();
    CHECK(results_of(d) == 1 && result_of(d)->status == KILN_UI_CONFIRM_NO, "confirm cancel: ... and the answer is delivered once");
}

void confirm_revoked() {
    setup();
    prepared();
    const KilnOwner x = fake::owner("mod:leaving"), y = fake::owner("mod:staying");
    const uint64_t done_q = ask(x, "Done");
    ui_frame();
    answers.push_back({false, 1});
    draw_point();  // answered, not delivered
    const uint64_t shown = ask(x, "Shown");
    draw_point();  // shown, nothing delivered yet
    const uint64_t waiting = ask(x, "Waiting"), other = ask(y, "Other");
    CHECK(kiln_draws() == 3 && last_title() == "Shown", "confirm revoke: one of the owner's questions shows");
    fake::revoke(x);
    for (int i = 0; i < 2; ++i) ui_frame();
    CHECK(!result_of(done_q) && !result_of(shown) && !result_of(waiting),
          "confirm revoke: the owner's questions (delivered, showing, waiting) go without a call");
    CHECK(last_title() == "Other", "confirm revoke: the next owner's question shows instead");
    answers.push_back({false, 0});
    ui_frame();
    CHECK(result_of(other) && result_of(other)->status == KILN_UI_CONFIRM_NO, "confirm revoke: other owners are unaffected");
    uint64_t id = 4;
    CHECK(ask_rc(x, "Again", &id) == KILN_ERR_REVOKED && id == 0, "confirm revoke: the retired owner is refused");
}

void confirm_fault() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:fault");
    const uint64_t a = ask(o, "A"), b = ask(o, "B");
    ui_frame();
    renderer_faults = true;
    const int calls = kiln_calls;
    ui_frame();
    KilnUiConfirmStatus s = status_now();
    const Got *ra = result_of(a), *rb = result_of(b);
    CHECK(kiln_calls == calls + 1 && regs_kept, "confirm fault: the faulting draw returns to the game's frame as it was");
    CHECK(ra && rb && ra->status == KILN_UI_CONFIRM_FAILED && rb->status == KILN_UI_CONFIRM_FAILED &&
              std::strstr(ra->reason.c_str(), "fault") && ra->reason == rb->reason,
          "confirm fault: every question (showing, waiting) ends FAILED with the reason ('%s')", ra ? ra->reason.c_str() : "");
    CHECK(s.available == 0 && std::strstr(s.reason, "fault") &&
              std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.confirm")) == 1 &&
              fake::logged("ui.confirm") >= 1,
          "confirm fault: off for the session: status says why, the row is off, kiln.log says so");
    renderer_faults = false;
    uint64_t id = 3;
    CHECK(ask_rc(o, "Later", &id) == KILN_ERR_UNAVAILABLE && id == 0, "confirm fault: a later request -> UNAVAILABLE");
    for (int i = 0; i < 3; ++i) ui_frame();
    CHECK(kiln_calls == calls + 1 && results_of(a) == 1 && results_of(b) == 1,
          "confirm fault: the renderer is never called again; each done() came once");
}

void confirm_fault_status_race() {
    const auto saved_row = env().row_available;
    static std::thread* fault_thread = nullptr;
    bool stayed_off = true;
    for (int attempt = 0; attempt < 32 && stayed_off; ++attempt) {
        setup();
        prepared();
        // Hold the state lock so the faulting UI thread pauses before recording its permanent refusal. A status on
        // another thread must not treat an intermediate "drawing off, ready still 1" as permission to reinstall.
        std::unique_lock lk(confirm::g->mu);
        std::atomic<bool> started{false};
        std::thread fault([&] {
            started.store(true);
            confirm::off(KILN_UI_CONFIRM_FAILED, "renderer fault");
        });
        fault_thread = &fault;
        while (!started.load()) std::this_thread::yield();
        for (int spin = 0; spin < 1000 && confirm::g_on.load(); ++spin) std::this_thread::yield();
        env().row_available = [](const char* name) {
            const bool available = fake::rows.count(name) != 0;  // the capability read can precede the fault report
            if (fault_thread && fault_thread->joinable()) fault_thread->join();
            return available;
        };
        lk.unlock();
        status_now();
        if (fault.joinable()) fault.join();
        fault_thread = nullptr;
        stayed_off = status_now().available == 0;
        env().row_available = saved_row;
    }
    CHECK(stayed_off, "confirm fault race: concurrent first-use status never reinstalls after a renderer fault");
}

void confirm_delivery() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:delivery");
    uint64_t a = 0, b = 0;
    int ua = 1, ub = 2;
    ask_rc(o, "Throws", &a, "B", "Y", "N", &ua, &throwing_done);
    ui_frame();
    answers.push_back({false, 1});
    ui_frame();
    b = ask(o, "Next", &ub);
    ui_frame();
    answers.push_back({false, 0});
    ui_frame();
    CHECK(results_of(a) == 1 && result_of(a)->user == &ua && results_of(b) == 1 && result_of(b)->user == &ub &&
              fake::logged("done") >= 1,
          "confirm delivery: a done() that throws is contained (kiln.log) and the next question is answered");
    // a done() that asks again: the new question is queued, its done comes later
    uint64_t again = 0;
    const uint64_t c = ask(o, "Ask again");
    on_got = [&](const KilnUiConfirmResult*) { again = ask(o, "Asked from done"); };
    ui_frame();
    answers.push_back({false, 1});
    ui_frame();
    CHECK(again != 0 && results_of(c) == 1 && results_of(again) == 0, "confirm delivery: done() may ask again");
    ui_frame();
    CHECK(last_title() == "Asked from done", "confirm delivery: ... and that question shows next");
    for (const auto& g : got) {
        CHECK(!g.in_mid && !g.in_renderer, "confirm delivery: done(%llu) ran after the frame, not inside the drawing",
              static_cast<unsigned long long>(g.id));
    }
}

void confirm_texts() {
    setup();
    prepared();
    const KilnOwner o = fake::owner("mod:texts");
    const auto before = text::usage("mod:texts").strings;
    std::string title = "Burn the letter?", body = "";
    uint64_t id = 0;
    CHECK(T()->request(o, KilnStr{title.data(), title.size()}, KilnStr{body.data(), 0}, S("Burn"), S("Keep"), &on_done,
                       nullptr, &id) == KILN_OK,
          "confirm texts: queued");
    const char* caller = title.data();
    title.assign("XXXXXXXXXXXXXXXX");
    ui_frame();
    ui_frame();
    CHECK(kiln_draws() == 2 && drawn.size() == 2 && drawn[0].title == "Burn the letter?" && drawn[0].title_p != caller &&
              drawn[0].title_p == drawn[1].title_p && drawn[0].title_n == 16 &&
              drawn[0].title_fnv == text::fnv64("Burn the letter?", 16),
          "confirm texts: the game gets Kiln's own permanent copy (the same bytes every frame, the game's hash)");
    CHECK(!drawn.empty() && drawn[0].body.empty(), "confirm texts: an empty body is an empty game text");
    CHECK(text::usage("mod:texts").strings == before + 3, "confirm texts: the texts are charged to the mod (%u)",
          text::usage("mod:texts").strings);
    // the text store's per-mod rate (128 new strings at once) refuses: BUFFER_TOO_SMALL, nothing queued
    const KilnOwner busy = fake::owner("mod:busy");
    KilnResult rc = KILN_OK;
    int n = 0;
    char t[32], b[32], y[32], no[32];
    for (; n < 60 && rc == KILN_OK; ++n) {
        std::snprintf(t, sizeof t, "T%d", n);
        std::snprintf(b, sizeof b, "B%d", n);
        std::snprintf(y, sizeof y, "Y%d", n);
        std::snprintf(no, sizeof no, "N%d", n);
        rc = ask_rc(busy, t, &id, b, y, no);
    }
    const KilnUiConfirmStatus busy_status = status_now();
    CHECK(rc == KILN_ERR_BUFFER_TOO_SMALL && id == 0 && n == 33 && busy_status.waiting == 32,
          "confirm texts: four new texts each, the 33rd question's text is refused -> BUFFER_TOO_SMALL, not queued "
          "(after %d, %u waiting)", n, busy_status.waiting);
    ui_app = 0;  // a frame without the game's frame context draws nothing
    const size_t drawn_before = kiln_draws();
    ui_frame();
    CHECK(kiln_draws() == drawn_before, "confirm: no UiApp published, nothing drawn");
    ui_app = addr(frame_context);
    ui_frame();
    CHECK(kiln_draws() == drawn_before + 1, "confirm: with the frame context it draws again");
}

}  // namespace cftest

static void native_confirm_tests() {
    cftest::confirm_table_and_install();
    cftest::confirm_install_publication();
    cftest::confirm_install_on_ui_tick();
    cftest::confirm_arguments();
    cftest::confirm_unavailable();
    cftest::confirm_yes_no_back();
    cftest::confirm_fifo();
    cftest::confirm_bound();
    cftest::confirm_vanilla();
    cftest::confirm_reentry_and_exception();
    cftest::confirm_cancel();
    cftest::confirm_revoked();
    cftest::confirm_fault();
    cftest::confirm_fault_status_race();
    cftest::confirm_delivery();
    cftest::confirm_texts();
}
