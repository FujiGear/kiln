// SPDX-License-Identifier: MIT
// kiln.ui.hudline (ui_native_hudline.cpp over ui_hudline_core.h) on fakes: the two call-site hooks in the HUD's
// LootLogWindow (the game's answer or Kiln's, the game's line only when the game said yes, Kiln's rows after it), the
// line record and its time on screen (from the first draw; a menu in between does not count), the rows limit, the
// banners pushed into the game's centre ring while it has room, the faults and refusals (Living Legends #41, #42).
namespace hltest {

alignas(16) uint8_t update_site[16], draw_site[16], state[0x100];
alignas(16) uint8_t app[0x100], data[0x200], cfg[0x100];
alignas(16) float margins[4] = {3.0f, 0, 0, 0};
uintptr_t ui_app = 0, update_fn = 0, draw_fn = 0;
constexpr uintptr_t kPush = 0x140d92b30ull, kChild = 0x140a3cbd0ull, kPlate = 0x140b82d20ull, kMargins = 0x1411cf100ull,
                    kLine = 0x140b1da10ull, kTextDraw = 0x140b25160ull, kEnd = 0x140a40080ull;
constexpr int64_t kRing = 0x100, kHead = 0x8, kTail = 0x10;

bool game_visible = false, draw_faults = false, call_faults = false;
int game_updates = 0, game_draws = 0;
std::vector<std::string> rows;
HudLineDraw last{};
std::vector<std::vector<uint8_t>> pushed;
std::vector<uintptr_t> pauses;
std::set<std::string> open;

// kiln.hooks without memory near the game writes a 14-byte jump (FF 25 + an address) over a site, not a 5-byte E9:
// the byte after the call is then inside the jump.
std::set<uintptr_t> far_sites;
KilnResult far_hook_mid(uintptr_t t, const char* label, KilnMidFn fn) {
    fake::mids.push_back({t, label, fn});
    if (far_sites.count(t)) {
        reinterpret_cast<uint8_t*>(t)[0] = 0xFF;
        reinterpret_cast<uint8_t*>(t)[1] = 0x25;
    }
    return KILN_OK;
}

void make_call(uint8_t* site, uintptr_t* target) {
    std::memset(site, 0x90, 16);
    site[0] = 0xE8;
    const int32_t rel = 0x1000;
    std::memcpy(site + 1, &rel, 4);
    *target = addr(site) + 5 + rel;
}

void ring(uint64_t head, uint64_t tail) {
    put(data, kRing + kHead, head);
    put(data, kRing + kTail, tail);
}

void setup() {
    fake::reset();
    hudline_reset_for_tests();
    make_call(update_site, &update_fn);
    make_call(draw_site, &draw_fn);
    std::memset(state, 0xAB, sizeof state);
    std::memset(app, 0, sizeof app);
    std::memset(data, 0, sizeof data);
    std::memset(cfg, 0, sizeof cfg);
    ui_app = addr(app);
    put(app, 0x10, addr(data));
    put(app, 0x18, addr(cfg));
    put(data, 0, uint64_t{1});
    put(cfg, 0x40, 14.0f);
    for (int i = 0; i < 16; ++i) cfg[0x50 + i] = static_cast<uint8_t>(0xC0 + i);
    ring(5, 3);
    fake::symbols = {{"ui/LootLogXpUpdateCall", addr(update_site)}, {"ui/LootLogXpDrawCall", addr(draw_site)},
                     {"ui/XpLineUpdate", update_fn}, {"ui/XpLineDraw", draw_fn}, {"ui/UiChildFrame", kChild},
                     {"ui/UiPlate", kPlate}, {"ui/UiNodeMargins", kMargins}, {"ui/XpLabelMargins", addr(margins)},
                     {"ui/NativeTextLine", kLine}, {"ui/NativeTextDraw", kTextDraw}, {"ui/UiFrameEnd", kEnd},
                     {"ui/UiApp", addr(&ui_app)}, {"ui/CenterMessagePush", kPush},
                     {"ui/NativeTextLineChildRet", kLine + 0x29}, {"ui/NativeTextLineSetupRet", kLine + 0x17a}};
    fake::constants = {{"ui/ui.config", 0x18}, {"ui/ui.data", 0x10}, {"ui/xp.frameObj", 0x40}, {"ui/xp.textObj", 0x20},
                       {"ui/xp.labelStyle", 0x30}, {"ui/xp.textShown", 0x5d}, {"ui/xp.smallSize", 0x40},
                       {"ui/xp.textNode", 0x28}, {"ui/xp.textFlags", 0xb0}, {"ui/xp.textSize", 0x9c},
                       {"ui/center.ring", kRing}, {"ui/center.head", kHead}, {"ui/center.tail", kTail},
                       {"ui/center.capacity", 16}, {"ui/center.entryBytes", 0x58}, {"ui/center.doorType", 9},
                       {"ui/center.doorSound", 0x50}, {"ui/center.new", 4}, {"ui/center.main", 8},
                       {"ui/center.second", 0x20}, {"ui/center.sound", 0x40}, {"ui/frame.open", 0x14}, {"ui/textline.closed", 0x16},
                       {"ui/text.lastDword", 0x140}, {"ui/frame.lastByte", 0x22}};
    open = {"ui.hud.lines", "ui.hud.banner"};
    fake::rows.insert("ui.hud.lines");
    fake::rows.insert("ui.hud.banner");
    game_visible = draw_faults = call_faults = false;
    game_updates = game_draws = 0;
    rows.clear();
    pushed.clear();
    pauses.clear();
    Env& e = env();
    e.feature_open = [](const char* n) { return open.count(n) != 0; };
    e.call_game = [](uintptr_t fn, uintptr_t a, uintptr_t b, uint64_t* rax) {
        if (call_faults) return false;
        if (fn == update_fn) {
            ++game_updates;
            *rax = (a == addr(state) && game_visible) ? 1 : 0;
        } else if (fn == draw_fn) {
            ++game_draws;
            *rax = 0;
        } else if (fn == kPush) {
            // the game copies the build's entry (ui/center.entryBytes) from Kiln's buffer
            const auto n = static_cast<size_t>(fake::constants.count("ui/center.entryBytes") ? fake::constants["ui/center.entryBytes"] : 0);
            pushed.emplace_back(reinterpret_cast<const uint8_t*>(a), reinterpret_cast<const uint8_t*>(a) + n);
            pauses.push_back(b);
            *rax = 0;
        } else {
            return false;
        }
        return true;
    };
    e.draw_hud_line = [](const HudLineDraw* d) {
        if (draw_faults) return false;
        last = *d;
        rows.emplace_back(d->text.p, d->text.n);
        return true;
    };
}

const KilnUiHudLineApi* T() { return hudline_table(); }

KilnUiHudLineState state_now(uint32_t kinds = 0) {
    KilnUiHudLineState s{};
    s.size = sizeof s;
    T()->prepare(kinds, &s);
    return s;
}

KilnResult line(const char* text, uint32_t tenths = 50) { return T()->post_line(KilnStr{text, std::strlen(text)}, tenths); }

// One HUD frame as LootLogWindow runs it: the update call; the draw call when the answer was true. Returns the answer.
bool frame(double step_ms = 100) {
    fake::clock_ms += step_ms;
    KilnRegisters r{};
    r.rcx = addr(state);
    r.rax = 0xFFFFFFFFFFFFFF00ull;
    r.rip = 0xDEAD;
    KilnMidFn up = mid_at("ui.hudline/LootLogXpUpdateCall");
    if (!up) return false;
    up(&r, nullptr);
    const bool answer = r.rip == 0xDEAD ? false : (r.rax & 0xFF) != 0;
    if (r.rip != 0xDEAD && r.rip != addr(update_site) + 5) return false;
    if (!answer) return false;
    KilnRegisters d{};
    d.rcx = addr(state);
    d.rip = 0xBEEF;
    if (KilnMidFn dr = mid_at("ui.hudline/LootLogXpDrawCall")) dr(&d, nullptr);
    return true;
}

void run() {
    setup();
    // ---- install: the draw site first, then the update site; both kinds ready ----
    KilnUiHudLineState s = state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    size_t at_draw = 99, at_update = 99;
    for (size_t i = 0; i < fake::mids.size(); ++i) {
        if (fake::mids[i].label == "ui.hudline/LootLogXpDrawCall") at_draw = i;
        if (fake::mids[i].label == "ui.hudline/LootLogXpUpdateCall") at_update = i;
    }
    CHECK(s.ready == (KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER) && at_draw < at_update &&
              fake::mids[at_draw].target == addr(draw_site) && fake::mids[at_update].target == addr(update_site),
          "hudline: both kinds ready, the draw call hooked before the update call (no frame answers yes without the draw hook)");
    s = state_now(KILN_UI_HUDLINE_LINES);
    CHECK(fake::mids.size() == 2, "hudline: prepare again installs nothing more");

    // ---- no Kiln line: the game's own answer, the game's own draw ----
    game_visible = false;
    CHECK(!frame() && game_updates == 1 && game_draws == 0, "hudline: no Kiln line and no XP gain: the game's answer (no), its function called once");
    game_visible = true;
    CHECK(frame() && game_updates == 2 && game_draws == 1 && rows.empty(),
          "hudline: an XP gain alone: the game's answer (yes) and the game's line drawn once, nothing of Kiln's");
    {
        KilnRegisters r{};
        r.rcx = addr(state);
        r.rax = 0xFFFFFFFFFFFFFF00ull;
        mid_at("ui.hudline/LootLogXpUpdateCall")(&r, nullptr);
        CHECK(r.rip == addr(update_site) + 5 && r.rax == 1, "hudline: the update hook returns past the call with the answer in rax");
        KilnRegisters d{};
        d.rcx = addr(state);
        mid_at("ui.hudline/LootLogXpDrawCall")(&d, nullptr);
        CHECK(d.rip == addr(draw_site) + 5, "hudline: the draw hook returns past the call");
        KilnRegisters lone{};
        lone.rip = 0xBEEF;
        const int before = game_draws;
        mid_at("ui.hudline/LootLogXpDrawCall")(&lone, nullptr);
        CHECK(lone.rip == 0xBEEF && game_draws == before, "hudline: a draw call without this frame's update leaves the game's call to run");
    }

    // ---- a Kiln line opens the column; the game's line is drawn only when the game said yes ----
    game_visible = false;
    game_draws = 0;
    char unterminated[32];
    std::memset(unterminated, 'x', sizeof unterminated);
    std::memcpy(unterminated, "Cade is waiting\nat the saw", 26);
    CHECK(T()->post_line(KilnStr{unterminated, 26}, 50) == KILN_OK, "hudline: a line is queued (its bytes need no NUL)");
    CHECK(frame() && game_draws == 0 && rows == std::vector<std::string>({"Cade is waiting", "at the saw"}),
          "hudline: a Kiln line alone opens the column; the game's line is not drawn (it would read XP +0); one row per text line");
    CHECK(last.child_fn == kChild && last.line_fn == kLine && last.margins_fn == kMargins && last.plate_fn == kPlate &&
              last.draw_fn == kTextDraw && last.end_fn == kEnd && last.style == addr(cfg) + 0x30 && last.shown == 0x3d &&
              last.node == 0x08 && last.flags == 0x90 && last.size_field == 0x7c && last.small_size == 14.0f &&
              std::memcmp(last.margins, margins, 16) == 0 && last.text.n == 10 && last.text.fnv == text::fnv64("at the saw", 10),
          "hudline: a row is drawn with the label's recipe: child frame, style, shown, node, flags, size, margins, plate, draw, end");
    CHECK(last.child_ret == kLine + 0x29 && last.setup_ret == kLine + 0x17a && last.frame_open == 0x14 &&
              last.frame_closed == 0x16,
          "hudline: a row carries the build's text constructor interval and frame flags for a fault's unwind");
    rows.clear();
    game_visible = true;
    CHECK(frame() && game_draws == 1 && rows.size() == 2, "hudline: an XP gain and a Kiln line: the game's line, then Kiln's rows");
    CHECK(std::all_of(state, state + sizeof state, [](uint8_t b) { return b == 0xAB; }) && fake::writes == 0,
          "hudline: the game's line state is never written");

    // ---- time on screen: from the first draw; a menu (no HUD frames) does not count ----
    setup();
    state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    line("Quest\nXP +50", 50);
    fake::clock_ms += 60000;  // an NPC dialogue for a minute: LootLogWindow is not built
    CHECK(state_now().waiting == 1, "hudline: a line posted under a menu waits for the HUD");
    int frames = 0;
    while (frame() && frames < 200) ++frames;
    CHECK(frames >= 49 && frames <= 51, "hudline: the line shows its five seconds once the HUD draws again (%d frames of 100 ms)", frames);
    line("again", 50);
    for (int i = 0; i < 20; ++i) frame();  // two seconds on screen
    fake::clock_ms += 30000;              // a menu opened while it was up
    frames = 0;
    while (frame() && frames < 200) ++frames;
    CHECK(frames >= 31 && frames <= 33, "hudline: a menu in between does not count (%d frames after it)", frames);
    CHECK(state_now().drawn == 2, "hudline: each line counts one first draw");

    // ---- rows: six at once; later lines wait for room; eight wait at most ----
    setup();
    state_now(KILN_UI_HUDLINE_LINES);
    line("a1\na2\na3", 10);
    line("b1\nb2\nb3", 20);
    line("c1\nc2\nc3", 10);
    frame();
    CHECK(rows == std::vector<std::string>({"a1", "a2", "a3", "b1", "b2", "b3"}), "hudline: six rows on screen, the third line waits");
    for (int i = 0; i < 11; ++i) frame();
    rows.clear();
    frame();
    CHECK(rows == std::vector<std::string>({"b1", "b2", "b3", "c1", "c2", "c3"}), "hudline: when the first line's time is over the next comes on");
    setup();
    state_now(KILN_UI_HUDLINE_LINES);
    bool all = true;
    for (int i = 0; i < 8; ++i) all &= line("w") == KILN_OK;
    CHECK(all && line("ninth") == KILN_ERR_BUFFER_TOO_SMALL, "hudline: eight lines wait at most; the ninth is refused, not dropped silently");
    setup();
    state_now(KILN_UI_HUDLINE_LINES);
    line("1\n2\n\n3\n4\n5\n6");
    frame();
    CHECK(rows == std::vector<std::string>({"1", "2", "3", "4 5 6"}), "hudline: four rows a line at most (empty rows left out, the rest joins the fourth)");

    // ---- arguments ----
    setup();
    CHECK(line("x") == KILN_ERR_UNAVAILABLE, "hudline: no line before prepare installed the hooks");
    state_now(KILN_UI_HUDLINE_LINES);
    std::string big(513, 'x');
    CHECK(T()->post_line(KilnStr{"", 0}, 50) == KILN_ERR_INVALID_ARGUMENT && line(big.c_str()) == KILN_ERR_INVALID_ARGUMENT &&
              T()->post_line(KilnStr{"a\0b", 3}, 50) == KILN_ERR_INVALID_ARGUMENT && line("\xff\xfe") == KILN_ERR_INVALID_ARGUMENT &&
              line("x", 9) == KILN_ERR_INVALID_ARGUMENT && line("x", 301) == KILN_ERR_INVALID_ARGUMENT &&
              line("\n\n") == KILN_ERR_INVALID_ARGUMENT && line(std::string(512, 'y').c_str(), 300) == KILN_OK,
          "hudline: empty, too long, a NUL, not UTF-8, a time outside 1..30 s, no row: refused; 512 bytes and 30 s are fine");
    CHECK(T()->post_banner(KilnStr{"b", 1}) == KILN_ERR_UNAVAILABLE, "hudline: no banner when only the lines were prepared");

    // ---- banners: the door message's entry, one a frame, only while the ring has room ----
    setup();
    state_now(KILN_UI_HUDLINE_BANNER | KILN_UI_HUDLINE_LINES);
    CHECK(T()->post_banner(KilnStr{"Marshall's caravan\narrives", 26}) == KILN_OK && T()->post_banner(KilnStr{"second", 6}) == KILN_OK,
          "hudline: two banners queued");
    ring(19, 3);  // full: 16 in the ring
    frame();
    CHECK(pushed.empty() && state_now().banners == 2, "hudline: a full ring takes nothing; the banners wait (the game would drop them)");
    ring(5, 3);
    frame();
    CHECK(pushed.size() == 1 && pauses[0] == 0, "hudline: one banner a frame, pushed without the loot-list pause");
    if (!pushed.empty()) {
        const uint8_t* e = pushed[0].data();
        text::GameText main{}, second{};
        std::memcpy(&main, e + 8, sizeof main);
        std::memcpy(&second, e + 0x20, sizeof second);
        CHECK(get<uint32_t>(e, 0) == 9 && e[4] == 1 && std::string(main.p, main.n) == "Marshall's caravan arrives" &&
                  main.fnv == text::fnv64(main.p, main.n) && second.n == 0 && second.fnv == 0xcbf29ce484222325ull &&
                  std::memcmp(e + 0x40, cfg + 0x50, 16) == 0 && get<uint64_t>(e, 0x50) == 0 && get<uint32_t>(e, 0x38) == 0,
              "hudline: the entry is the door message's: type 9, new, the text on one line with its hash, an empty second text, the door's sound");
    }
    frame();
    CHECK(pushed.size() == 2 && state_now().banners == 0 && state_now().pushed == 2, "hudline: the second banner the next frame");
    put(data, 0, uint64_t{0});
    T()->post_banner(KilnStr{"later", 5});
    frame();
    CHECK(pushed.size() == 2, "hudline: no UI data yet: the banner waits");

    // ---- banners alone: only the update call is hooked; it answers the game's own answer ----
    setup();
    open = {"ui.hud.banner"};
    s = state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    CHECK(s.ready == KILN_UI_HUDLINE_BANNER && fake::mids.size() == 1 && line("x") == KILN_ERR_UNAVAILABLE,
          "hudline: a build without ui.hud.lines: banners only, the draw call left alone");
    T()->post_banner(KilnStr{"solo", 4});
    game_visible = false;
    CHECK(!frame() && pushed.size() == 1, "hudline: the banner goes out from the update call; the answer stays the game's");

    // A caller can prepare the two kinds separately. Only the draw-site bytes at the time
    // lines are installed determine whether returning five bytes past the site is safe.
    setup();
    state_now(KILN_UI_HUDLINE_BANNER);
    draw_site[0] = 0x90;  // no longer a call since the banner hook was installed
    s = state_now(KILN_UI_HUDLINE_LINES);
    CHECK(s.ready == KILN_UI_HUDLINE_BANNER && fake::mids.size() == 1,
          "hudline: staged line preparation checks the current draw instruction before hooking it");

    // Leaving world A with notices waiting under a menu must not replay them in world B.
    setup();
    state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    line("already shown");
    T()->post_banner(KilnStr{"in ring", 7});
    frame();
    ring(6, 3);
    line("under menu");
    T()->post_banner(KilnStr{"waiting", 7});
    KilnWorldEvent world{sizeof(KilnWorldEvent), KILN_WORLD_STOPPING, KILN_WORLD_SERVER, 1, 0};
    hudline_world_event(&world, nullptr);
    CHECK(state_now().banners == 1, "hudline: a hosted server boundary leaves the client HUD alone");
    world.kind = KILN_WORLD_CLIENT;
    hudline_world_event(&world, nullptr);
    s = state_now();
    CHECK(s.waiting == 0 && s.shown == 0 && s.banners == 0, "hudline: a client stop clears its pending and visible notices");
    line("during disconnect");
    world.event = KILN_WORLD_STARTED;
    ++world.session;
    hudline_world_event(&world, nullptr);
    rows.clear();
    for (int f = 0; f < 20; ++f) frame();
    CHECK(rows.empty() && pushed.size() == 1 && hudline_texts_for_tests() == 1,
          "hudline: entering the next world clears stale posts and preserves text still owned by the game ring");
    line("new world");
    frame();
    CHECK(rows == std::vector<std::string>{"new world"}, "hudline: the new world's HUD accepts fresh notices");

    // The SEH guard has already captured the native stack for this row. A constructor fault during
    // text setup owns a nested child; after construction only the outer row still needs an end.
    for (const uint32_t moved : {0u, 8u}) {  // client 26430625's interval and flags, then a build where both moved
        HudLineDraw d{};
        d.line_fn = kLine;
        d.child_ret = kLine + 0x29 + moved, d.setup_ret = kLine + 0x17a + moved;
        d.frame_open = static_cast<int32_t>(0x14 + moved), d.frame_closed = static_cast<int32_t>(0x16 + moved);
        uint8_t row_frame[0x28]{}, text_frame[0x28]{};
        static std::vector<void*> ended;
        auto end = [](uintptr_t, void* frame) { ended.push_back(frame); return true; };
        uintptr_t stack[]{0xcafe, d.setup_ret};  // fault in the constructor's style helper
        text_frame[d.frame_open] = 1;
        ended.clear();
        end_faulted_hud_row(d, row_frame, text_frame, stack, 2, end);
        CHECK(ended == (std::vector<void*>{text_frame, row_frame}), "hudline: a fault in text setup ends the inner frame first (+%u)", moved);
        ended.clear();
        stack[1] = d.child_ret;  // a caller's return address at the child's return point: its constructor still runs
        end_faulted_hud_row(d, row_frame, text_frame, stack, 2, end);
        CHECK(ended.empty(), "hudline: no unwind while the inner child's constructor runs (+%u)", moved);
        ended.clear();
        stack[1] = d.setup_ret + 0x27;  // fault in the constructor's own pop
        end_faulted_hud_row(d, row_frame, text_frame, stack, 2, end);
        CHECK(ended.empty(), "hudline: recovery never retries the text constructor's own pop (+%u)", moved);
        ended.clear();
        text_frame[d.frame_closed] = 1;
        stack[1] = d.setup_ret;
        end_faulted_hud_row(d, row_frame, text_frame, stack, 2, end);
        CHECK(ended == std::vector<void*>{row_frame}, "hudline: an already closed text frame is left alone (+%u)", moved);
    }

    // ---- faults and refusals ----
    setup();
    state_now(KILN_UI_HUDLINE_LINES);
    line("boom");
    draw_faults = true;
    frame();
    s = state_now();
    CHECK(!(s.ready & KILN_UI_HUDLINE_LINES) && fake::logged("ui.hud.lines") >= 1 &&
              std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.hud.lines")) == 1,
          "hudline: a faulted draw turns the lines off for the session, with one kiln.log line and the row off");
    {
        KilnRegisters r{};
        r.rcx = addr(state);
        r.rip = 0xDEAD;
        const int before = game_updates;
        mid_at("ui.hudline/LootLogXpUpdateCall")(&r, nullptr);
        CHECK(r.rip == 0xDEAD && game_updates == before && line("x") == KILN_ERR_UNAVAILABLE,
              "hudline: off: the hook leaves the game's call to run as it is; posts are refused");
    }
    setup();
    update_site[0] = 0xE9;  // another module turned the call into a jump
    s = state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    CHECK(s.ready == 0 && fake::mids.empty() && fake::logged("not a call") >= 1,
          "hudline: a site that is not the game's call is left alone (both kinds off, logged)");
    setup();
    fake::layout_supported = false;
    CHECK(state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER).ready == 0 && fake::mids.empty(),
          "hudline: another client build: nothing installed");
    // a fault's unwind needs the build's text constructor interval and frame flags: without them, or with an interval
    // that is not one, no line is drawn
    for (int bad = 0; bad < 4; ++bad) {
        setup();
        if (bad == 0) fake::symbols.erase("ui/NativeTextLineSetupRet");
        if (bad == 1) fake::constants.erase("ui/frame.open");
        if (bad == 2) fake::symbols["ui/NativeTextLineSetupRet"] = kLine + 0x20;  // before the child's return point
        if (bad == 3) fake::constants["ui/textline.closed"] = 0x400;              // outside Kiln's text object copy
        CHECK(!(state_now(KILN_UI_HUDLINE_LINES).ready & KILN_UI_HUDLINE_LINES),
              "hudline: the lines stay off without a usable unwind interval or frame flag (%d)", bad);
    }
    // A resolved entry point is not proof that the game's constructors fit Kiln's stack buffers.
    for (int bad = 0; bad < 6; ++bad) {
        setup();
        fake::constants["ui/text.lastDword"] = 0x140;
        fake::constants["ui/frame.lastByte"] = 0x22;
        if (bad == 0) fake::constants.erase("ui/text.lastDword");
        if (bad == 1) fake::constants.erase("ui/frame.lastByte");
        if (bad == 2) fake::constants["ui/text.lastDword"] = 0x200;
        if (bad == 3) fake::constants["ui/frame.lastByte"] = 0x80;
        if (bad == 4) fake::constants["ui/text.lastDword"] = -1;
        if (bad == 5) fake::constants["ui/frame.lastByte"] = -1;
        const auto checked = state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
        CHECK(checked.ready == KILN_UI_HUDLINE_BANNER && !mid_at("ui.hudline/LootLogXpDrawCall"),
              "hudline: an absent/odd constructor extent keeps only lines off (%d)", bad);
    }
    // Since 0.2.0-dev.32.16 the entry's size and the fields Kiln writes are the build's (the drawers' captures,
    // ui/center.new, main, second and sound): a build that moved them gets its own entry; one whose fields are missing,
    // leave the entry or overlap keeps only the banner off.
    setup();
    fake::constants["ui/center.entryBytes"] = 0x68;
    fake::constants["ui/center.new"] = 5;
    fake::constants["ui/center.main"] = 0x10;
    fake::constants["ui/center.second"] = 0x28;
    fake::constants["ui/center.sound"] = 0x50;
    CHECK(state_now(KILN_UI_HUDLINE_BANNER | KILN_UI_HUDLINE_LINES).ready == (KILN_UI_HUDLINE_BANNER | KILN_UI_HUDLINE_LINES),
          "hudline (moved entry): both kinds on with the build's entry");
    T()->post_banner(KilnStr{"moved", 5});
    frame();
    CHECK(pushed.size() == 1 && pushed[0].size() == 0x68, "hudline (moved entry): one entry of the build's size pushed");
    if (pushed.size() == 1 && pushed[0].size() == 0x68) {
        const uint8_t* e = pushed[0].data();
        text::GameText main{}, second{};
        std::memcpy(&main, e + 0x10, sizeof main);
        std::memcpy(&second, e + 0x28, sizeof second);
        CHECK(get<uint32_t>(e, 0) == 9 && e[4] == 0 && e[5] == 1 && main.p && std::string(main.p, main.n) == "moved" &&
                  second.n == 0 && second.fnv == 0xcbf29ce484222325ull && std::memcmp(e + 0x50, cfg + 0x50, 16) == 0 &&
                  get<uint64_t>(e, 8) == 0,
              "hudline (moved entry): new, the texts and the sound at the build's offsets, nothing at the old ones");
    }
    const char* fields[] = {"ui/center.new", "ui/center.main", "ui/center.second", "ui/center.sound"};
    for (const char* f : fields) {
        setup();
        fake::constants.erase(f);
        CHECK(state_now(KILN_UI_HUDLINE_BANNER | KILN_UI_HUDLINE_LINES).ready == KILN_UI_HUDLINE_LINES,
              "hudline: without %s the banner stays off, the lines on", f);
    }
    for (int bad = 0; bad < 5; ++bad) {
        setup();
        if (bad == 0) fake::constants["ui/center.sound"] = 0x50;        // 16 bytes past a 0x58-byte entry
        if (bad == 1) fake::constants["ui/center.second"] = 0x10;       // over the main text
        if (bad == 2) fake::constants["ui/center.new"] = 2;             // inside the type
        if (bad == 3) fake::constants["ui/center.entryBytes"] = 0x400;  // larger than Kiln's buffer
        if (bad == 4) fake::constants["ui/center.main"] = -8;
        CHECK(state_now(KILN_UI_HUDLINE_BANNER | KILN_UI_HUDLINE_LINES).ready == KILN_UI_HUDLINE_LINES && pushed.empty(),
              "hudline: an entry whose fields do not fit keeps only the banner off (%d)", bad);
    }
    setup();
    fake::client_side = false;
    KilnUiHudLineState srv{};
    srv.size = sizeof srv;
    CHECK(T()->prepare(KILN_UI_HUDLINE_LINES, &srv) == KILN_ERR_UNAVAILABLE && fake::mids.empty(), "hudline: a server has no HUD");
    fake::client_side = true;
    KilnUiHudLineState small{};
    small.size = 8;
    CHECK(T()->prepare(0, &small) == KILN_ERR_INVALID_ARGUMENT && T()->prepare(0, nullptr) == KILN_ERR_INVALID_ARGUMENT,
          "hudline: prepare checks its out record");
    setup();
    state_now(KILN_UI_HUDLINE_LINES);
    line("x");
    call_faults = true;
    {
        KilnRegisters r{};
        r.rcx = addr(state);
        r.rip = 0xDEAD;
        mid_at("ui.hudline/LootLogXpUpdateCall")(&r, nullptr);
        CHECK(r.rip == addr(update_site) + 5 && (r.rax & 0xFF) == 0 && !(state_now().ready & KILN_UI_HUDLINE_LINES),
              "hudline: the game's function faulting inside Kiln's call: answer no, past the call (it ran already), Kiln's kinds off");
    }

    // ---- a 14-byte jump over a call: Kiln cannot return to the byte after the call (it is inside the jump) ----
    {
        const auto was = env().hook_mid;
        setup();
        env().hook_mid = &far_hook_mid;
        far_sites = {addr(update_site)};
        s = state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
        KilnRegisters r{};
        r.rcx = addr(state);
        r.rip = 0xDEAD;
        if (KilnMidFn up = mid_at("ui.hudline/LootLogXpUpdateCall")) up(&r, nullptr);
        CHECK(s.ready == 0 && r.rip == 0xDEAD && fake::logged("14-byte") >= 1,
              "hudline: a 14-byte jump over the update call: both kinds off (logged), the hook leaves the game's call to run");
        setup();
        env().hook_mid = &far_hook_mid;
        far_sites = {addr(draw_site)};
        s = state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
        game_visible = true;
        KilnRegisters u{};
        u.rcx = addr(state);
        if (KilnMidFn up = mid_at("ui.hudline/LootLogXpUpdateCall")) up(&u, nullptr);
        KilnRegisters d{};
        d.rcx = addr(state);
        d.rip = 0xBEEF;
        const int before = game_draws;
        if (KilnMidFn dr = mid_at("ui.hudline/LootLogXpDrawCall")) dr(&d, nullptr);
        CHECK(s.ready == KILN_UI_HUDLINE_BANNER && (u.rax & 0xFF) == 1 && d.rip == 0xBEEF && game_draws == before,
              "hudline: a 14-byte jump over the draw call: no lines (banners still go), the game's draw call runs as it is");
        far_sites.clear();
        env().hook_mid = was;
    }

    // ---- texts: Kiln's own copies, held by the lines and banners that use them, then let go ----
    // A mod that posts a new text every second (a timer) must not fill a store that lives for the process: kiln.ui.values'
    // store is shared by every provider (65,536 strings in all) and frees nothing.
    setup();
    state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    bool every = true;
    for (int i = 0; i < 2000 && every; ++i) {
        char t[48];
        std::snprintf(t, sizeof t, "Next wave in %d s", i);
        every = line(t, 10) == KILN_OK;
        for (int f = 0; f < 12; ++f) frame();  // a second on screen, then gone
    }
    CHECK(every && hudline_texts_for_tests() <= 16 && text::usage("kiln:notices").strings == 0,
          "hudline: a new text every second keeps a bounded number of texts, none in the process-lifetime store (%zu kept)",
          hudline_texts_for_tests());
    setup();
    state_now(KILN_UI_HUDLINE_LINES);
    line("Quest\nXP +50", 10);
    line("Quest\nXP +30", 10);
    CHECK(hudline_texts_for_tests() == 3, "hudline: one copy of a text however many lines hold it (%zu)", hudline_texts_for_tests());
    for (int f = 0; f < 12; ++f) frame();  // both on screen for a second, then gone
    CHECK(hudline_texts_for_tests() == 3, "hudline: a text stays a while after its line went (the game may read the last frame's)");
    for (int f = 0; f < 12; ++f) frame();
    CHECK(hudline_texts_for_tests() == 0, "hudline: then it goes (%zu kept)", hudline_texts_for_tests());

    // a banner's text: the game keeps the pointer in its ring until it pops the message, possibly minutes later
    setup();
    state_now(KILN_UI_HUDLINE_LINES | KILN_UI_HUDLINE_BANNER);
    ring(5, 3);
    T()->post_banner(KilnStr{"The caravan arrives", 19});
    frame();
    text::GameText held{};
    if (!pushed.empty()) std::memcpy(&held, pushed[0].data() + 8, sizeof held);
    ring(6, 3);  // the game holds it at 5, its head before the push
    for (int f = 0; f < 600; ++f) frame();  // a minute: the messages before it still show
    CHECK(pushed.size() == 1 && held.p && std::string(held.p, held.n) == "The caravan arrives" && hudline_texts_for_tests() == 1,
          "hudline: a banner's text lives while the game's ring holds the banner");
    ring(6, 6);  // the game popped it
    for (int f = 0; f < 20; ++f) frame();
    CHECK(hudline_texts_for_tests() == 0, "hudline: the game popped the banner: its text goes (%zu kept)", hudline_texts_for_tests());
    T()->post_banner(KilnStr{"Again", 5});
    frame();  // pushed at 6
    ring(1, 0);  // another world: the game's centre ring started again
    for (int f = 0; f < 20; ++f) frame();
    CHECK(pushed.size() == 2 && hudline_texts_for_tests() == 0, "hudline: a ring that started again holds none of Kiln's banners");

    // CenterMessagePush(31) writes slot 15, sets head to 16 and subtracts 16 from tail.
    // Both this banner and one already waiting still belong to the same live ring.
    setup();
    state_now(KILN_UI_HUDLINE_BANNER);
    ring(29, 27);
    T()->post_banner(KilnStr{"earlier", 7});
    frame();
    ring(31, 27);
    T()->post_banner(KilnStr{"at wrap", 7});
    frame();
    ring(16, 11);
    for (int f = 0; f < 20; ++f) frame();
    CHECK(hudline_texts_for_tests() == 2, "hudline: rebased counters retain both queued banner texts");
    ring(16, 14);
    for (int f = 0; f < 20; ++f) frame();
    CHECK(hudline_texts_for_tests() == 1, "hudline: the rebased tail releases only the earlier banner");
    ring(16, 16);
    for (int f = 0; f < 20; ++f) frame();
    CHECK(hudline_texts_for_tests() == 0, "hudline: the last popped banner releases its text");
}

}  // namespace hltest

static void native_hudline_tests() { hltest::run(); }
