// SPDX-License-Identifier: MIT
// kiln.ui's offline chat (lane chat-offline; chat_offline.h): the three mid hooks' decisions over fake registers and fake
// game memory, the line queue, and Kiln.Ui's private ops on the chat_search slot. Fake session states: offline (the
// game's play.online byte 0), online (hosted or joined: 1), an unreadable byte; Kiln.Chat ready or not.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "chat_offline.h"

using namespace kui::chat_offline;

namespace {
int g_checks = 0;
#define CHECK(x)                                                                    \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "chat_offline_test: FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

// Fake game memory: play objects (their online byte at kOnline) and the HUD's {data, length} slices.
constexpr uintptr_t kOnline = 0x467732;  // not a game value here: a test vector (sigdb chatui/play.online on 27063612)
constexpr uintptr_t kHudScreen = 0x1CD8;  // test vector: the measured clients' current screen byte
std::map<uintptr_t, uint8_t> g_bytes;
std::map<uintptr_t, std::string> g_slices;
bool read_byte(uintptr_t at, uint8_t* out) {
    const auto it = g_bytes.find(at);
    if (it == g_bytes.end()) return false;
    *out = it->second;
    return true;
}
bool read_line(uintptr_t slice, std::string* out) {
    const auto it = g_slices.find(slice);
    if (it == g_slices.end()) return false;
    *out = it->second;
    return true;
}

Sites sites() {
    Sites s;
    s.gate_resume = 0x1000;
    s.open_resume = 0x2000;
    s.send_return = 0x3000;
    s.online = kOnline;
    s.hud_screen = kHudScreen;
    s.screen_steps = {1, 28, 2, 12};  // test vectors: the HUD's four screens (1, 29, 31, 43)
    return s;
}

KilnRegisters regs(uintptr_t rip) {
    KilnRegisters r{};
    r.rip = rip;
    r.rax = 0x55;
    return r;
}

const Hooks kHooks{&read_byte, &read_line};

void valid_lines() {
    CHECK(valid_line("hello"));
    CHECK(valid_line("/help 2"));
    CHECK(valid_line("gr\xC3\xBC\xC3\x9F" "e \xE2\x9C\x93 \xF0\x9F\x94\xA5"));  // UTF-8, 2/3/4-byte forms
    CHECK(!valid_line(""));
    CHECK(!valid_line("   "));                     // only spaces: nothing to say
    CHECK(!valid_line("a\tb"));                    // control characters never come from the field
    CHECK(!valid_line(std::string("a\0b", 3)));
    CHECK(!valid_line("a\x7F"));
    CHECK(!valid_line("\xC2\x85"));                // C1 control (NEL)
    CHECK(!valid_line("\xC0\xAF"));                // overlong '/'
    CHECK(!valid_line("\xED\xA0\x80"));            // a surrogate
    CHECK(!valid_line("\xF4\x90\x80\x80"));        // past U+10FFFF
    CHECK(!valid_line("\xE2\x9C"));                // cut in the middle of a character
    CHECK(valid_line(std::string(kMaxLineBytes, 'x')));
    CHECK(!valid_line(std::string(kMaxLineBytes + 1, 'x')));
}

void gate_offline_draws_online_does_not() {
    Offline o;
    const Sites s = sites();
    const uintptr_t play = 0x7000000;
    g_bytes[play + kHudScreen] = 1;
    g_bytes[play + kOnline] = 0;  // offline
    // off until installed (enabled) and Kiln.Chat ready: the game's own test runs (rip untouched)
    KilnRegisters r = regs(0xAAAA);
    r.rax = play;
    on_gate(o, s, kHooks, r, 100);
    CHECK(r.rip == 0xAAAA && !o.takes_send());
    o.enable(true);
    on_gate(o, s, kHooks, r, 110);
    CHECK(r.rip == 0xAAAA && !o.takes_send());  // enabled, but Kiln.Chat not ready: today's behaviour
    o.ready(true);
    on_gate(o, s, kHooks, r, 120);
    CHECK(r.rip == s.gate_resume && o.takes_send());  // offline: Kiln draws the chat
    CHECK(r.rax == play);                              // nothing else changes: the screen test reads rax next
    CHECK(o.offline_session(120));

    // online (hosted or joined): the game draws its chat itself; Kiln never redirects nor takes the send
    g_bytes[play + kOnline] = 1;
    r = regs(0xBBBB);
    r.rax = play;
    on_gate(o, s, kHooks, r, 130);
    CHECK(r.rip == 0xBBBB && !o.takes_send());
    CHECK(!o.offline_session(130));
    g_bytes[play + kOnline] = 0x2A;  // any non-zero byte is "online"
    r = regs(0xBBBB);
    r.rax = play;
    on_gate(o, s, kHooks, r, 131);
    CHECK(r.rip == 0xBBBB);

    // an unreadable play pointer: never a guess, the game's test runs
    r = regs(0xCCCC);
    r.rax = 0x1234;
    on_gate(o, s, kHooks, r, 140);
    CHECK(r.rip == 0xCCCC && !o.takes_send());

    // the player's switch off (enable false): never
    g_bytes[play + kHudScreen] = 1;
    g_bytes[play + kOnline] = 0;
    o.enable(false);
    r = regs(0xDDDD);
    r.rax = play;
    on_gate(o, s, kHooks, r, 150);
    CHECK(r.rip == 0xDDDD && !o.takes_send());
}

void open_follows_the_drawn_chat() {
    Offline o;
    const Sites s = sites();
    const uintptr_t play = 0x7100000;
    g_bytes[play + kHudScreen] = 1;
    g_bytes[play + kOnline] = 0;
    o.enable(true);
    o.ready(true);
    KilnRegisters r = regs(0x5555);
    r.r15 = play;
    on_open(o, s, kHooks, r, 50);
    CHECK(r.rip == 0x5555);  // Kiln never drew the chat: Enter stays the game's
    KilnRegisters g = regs(0);
    g.rax = play;
    on_gate(o, s, kHooks, g, 1000);
    r = regs(0x5555);
    r.r15 = play;
    on_open(o, s, kHooks, r, 1000 + kOpenWindowMs);
    CHECK(r.rip == s.open_resume);  // Enter opens the chat Kiln draws
    r = regs(0x5555);
    r.r15 = play;
    on_open(o, s, kHooks, r, 1000 + kOpenWindowMs + 1);
    CHECK(r.rip == 0x5555);  // stale: the chat was not drawn lately (hidden, another screen, online now)
    r = regs(0x5555);
    r.r15 = play;
    on_open(o, s, kHooks, r, 999);
    CHECK(r.rip == 0x5555);  // a clock that went back is not "recent"
    o.ready(false);
    r = regs(0x5555);
    r.r15 = play;
    on_open(o, s, kHooks, r, 1001);
    CHECK(r.rip == 0x5555);  // Kiln.Chat cannot take lines: the chat does not open
    // online: the gate never draws, so Enter is only ever the game's (it opens its own chat)
    o.ready(true);
    g_bytes[play + kOnline] = 1;
    on_gate(o, s, kHooks, g, 2000);
    r = regs(0x5555);
    r.r15 = play;
    on_open(o, s, kHooks, r, 2000);
    CHECK(r.rip == 0x5555);
}

void open_never_displaces_another_screen() {
    Offline o;
    const Sites s = sites();
    const uintptr_t play = 0x7500000;
    g_bytes[play + kOnline] = 0;
    g_bytes[play + kHudScreen] = 1;  // InGame
    o.enable(true);
    o.ready(true);
    KilnRegisters g = regs(0);
    g.rax = play;
    on_gate(o, s, kHooks, g, 1000);

    // The HUD drew chat, then a different screen opened before the next HUD frame. The 500 ms cache is not permission
    // to replace that screen. The input program has the current play pointer in r15.
    g_bytes[play + kHudScreen] = 2;  // a screen on which the game's HUD does not draw chat
    KilnRegisters r = regs(0x5555);
    r.r15 = play;
    const KilnRegisters before = r;
    on_open(o, s, kHooks, r, 1001);
    CHECK(std::memcmp(&r, &before, sizeof r) == 0);

    // Even another HUD frame on that screen must not claim chat was drawn.
    g.rip = 0xAAAA;
    on_gate(o, s, kHooks, g, 1002);
    CHECK(g.rip == 0xAAAA && !o.takes_send());
    on_open(o, s, kHooks, r, 1003);
    CHECK(std::memcmp(&r, &before, sizeof r) == 0);

    // Mirror all four screens accepted by the game's own dispatcher. A failed current-screen read refuses safely.
    for (const uint8_t screen : {1, 29, 31, 43}) {
        g_bytes[play + kHudScreen] = screen;
        g.rip = 0xAAAA;
        on_gate(o, s, kHooks, g, 1010);
        CHECK(g.rip == s.gate_resume);
        r = before;
        on_open(o, s, kHooks, r, 1011);
        CHECK(r.rip == s.open_resume);
    }
    g_bytes.erase(play + kHudScreen);
    r = before;
    on_open(o, s, kHooks, r, 1012);
    CHECK(std::memcmp(&r, &before, sizeof r) == 0);

    // A session switch between draw and Enter must also leave every register alone (hosted and joined).
    g_bytes[play + kHudScreen] = 1;
    for (const uint8_t online : {1, 42}) {
        g_bytes[play + kOnline] = online;
        r = before;
        on_open(o, s, kHooks, r, 1013);
        CHECK(std::memcmp(&r, &before, sizeof r) == 0);
    }
    g_bytes.erase(play + kOnline);
    r = before;
    on_open(o, s, kHooks, r, 1014);
    CHECK(std::memcmp(&r, &before, sizeof r) == 0);
}

void send_is_taken_only_in_kilns_chat() {
    Offline o;
    const Sites s = sites();
    const uintptr_t play = 0x7200000, slice = 0x7300000;
    g_bytes[play + kOnline] = 1;  // online first
    o.enable(true);
    o.ready(true);
    KilnRegisters g = regs(0);
    g.rax = play;
    on_gate(o, s, kHooks, g, 10);
    g_slices[slice] = "/help";
    KilnRegisters r = regs(0x6000);
    r.rdx = slice;
    CHECK(!on_send(o, s, kHooks, r).has_value());
    CHECK(r.rip == 0x6000 && r.rax == 0x55 && o.pending() == 0);  // online: the game's QueueChatMessage runs

    g_bytes[play + kHudScreen] = 1;
    g_bytes[play + kOnline] = 0;  // offline
    on_gate(o, s, kHooks, g, 20);
    r = regs(0x6000);
    r.rdx = slice;
    auto pushed = on_send(o, s, kHooks, r);
    CHECK(pushed == Push::Queued);
    CHECK(r.rip == s.send_return && r.rax == 1);  // the call is skipped; al = 1: the HUD clears the field as after a send
    CHECK(o.pending() == 1);

    // a line Kiln cannot take is still never sent (offline the game would drop it too); al = 0: no send sound, no clear
    g_slices[slice] = "bad\x01line";
    r = regs(0x6000);
    r.rdx = slice;
    pushed = on_send(o, s, kHooks, r);
    CHECK(pushed == Push::Invalid && r.rip == s.send_return && r.rax == 0);
    r = regs(0x6000);
    r.rdx = 0x1;  // the slice cannot be read
    pushed = on_send(o, s, kHooks, r);
    CHECK(pushed == Push::Invalid && r.rip == s.send_return && r.rax == 0);
    CHECK(o.pending() == 1);

    Line line;
    size_t left = 99;
    CHECK(o.take(&line, &left) && line.text == "/help" && line.origin == Origin::Typed && left == 0);
    CHECK(!o.take(&line, &left) && left == 0);
}

void queue_is_bounded_and_ordered() {
    Offline o;
    o.enable(true);
    CHECK(o.push("hi", Origin::Typed) == Push::NotReady);
    o.ready(true);
    for (size_t i = 0; i < kMaxQueued; ++i) CHECK(o.push("line " + std::to_string(i), Origin::Typed) == Push::Queued);
    CHECK(o.push("one too many", Origin::Typed) == Push::Full);
    Line l;
    size_t left = 0;
    CHECK(o.take(&l, &left) && l.text == "line 0" && left == kMaxQueued - 1);
    o.clear();
    CHECK(o.pending() == 0 && !o.take(&l, &left));
}

void managed_ops() {
    Offline o;
    KilnUiChatSearch io{};
    io.size = sizeof io;
    io.operation = 4;
    io.active = 1;
    CHECK(chat_io(o, &io, false, 0) == KILN_ERR_UNAVAILABLE);  // not installed on this build: Kiln.Ui stays idle
    CHECK(!o.is_ready());
    o.enable(true);
    CHECK(chat_io(o, &io, true, 0) == KILN_OK && o.is_ready() && io.field == 1 && io.total == 0);
    io.active = 0;
    CHECK(chat_io(o, &io, true, 0) == KILN_OK && !o.is_ready());
    io.active = 1;
    chat_io(o, &io, true, 0);

    // the session flag rides along (revision): the game said offline a moment ago
    const uintptr_t play = 0x7400000;
    g_bytes[play + kHudScreen] = 1;
    g_bytes[play + kOnline] = 0;
    KilnRegisters g = regs(0);
    g.rax = play;
    on_gate(o, sites(), kHooks, g, 5000);
    io.operation = 4;
    CHECK(chat_io(o, &io, true, 5100) == KILN_OK && io.revision == 1);
    CHECK(chat_io(o, &io, true, 5000 + kSessionWindowMs + 1) == KILN_OK && io.revision == 0);

    const std::string longest(kMaxLineBytes, 'y');
    CHECK(o.push("/creative", Origin::Typed) == Push::Queued);
    CHECK(o.push(longest, Origin::Typed) == Push::Queued);
    KilnUiChatSearch take{};
    take.size = sizeof take;
    take.operation = 5;
    std::memset(take.lines, 0x7A, sizeof take.lines);
    CHECK(chat_io(o, &take, true, 0) == KILN_OK && take.count == 1 && take.query_len == 9 && take.total == 1);
    CHECK(std::string(take.lines[0]) == "/creative" && take.index == static_cast<uint32_t>(Origin::Typed));
    CHECK(chat_io(o, &take, true, 0) == KILN_OK && take.count == 1 && take.query_len == kMaxLineBytes && take.total == 0);
    CHECK(std::string(take.lines[0], kMaxLineBytes) == longest && take.lines[0][kMaxLineBytes] == 0);
    CHECK(chat_io(o, &take, true, 0) == KILN_OK && take.count == 0 && take.query_len == 0 && take.total == 0);

    KilnUiChatSearch small{};
    small.size = 8;  // an older or broken caller
    small.operation = 5;
    CHECK(chat_io(o, &small, true, 0) == KILN_ERR_INVALID_ARGUMENT);
    KilnUiChatSearch other{};
    other.size = sizeof other;
    other.operation = 9;
    CHECK(chat_io(o, &other, true, 0) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(is_offline_op(4) && is_offline_op(5) && !is_offline_op(1) && !is_offline_op(2) && !is_offline_op(3));
}

void threads() {
    // the UI thread pushes while the world's tick takes: every queued line arrives once, in order
    Offline o;
    o.enable(true);
    o.ready(true);
    constexpr int kLines = 2000;
    std::vector<std::string> got;
    std::thread ui([&] {
        for (int i = 0; i < kLines;) {
            if (o.push("l" + std::to_string(i), Origin::Typed) == Push::Queued) ++i;
            else std::this_thread::yield();
        }
    });
    while (static_cast<int>(got.size()) < kLines) {
        Line l;
        if (o.take(&l, nullptr)) got.push_back(l.text);
        else std::this_thread::yield();
    }
    ui.join();
    for (int i = 0; i < kLines; ++i) CHECK(got[static_cast<size_t>(i)] == "l" + std::to_string(i));
}
}  // namespace

int main() {
    valid_lines();
    gate_offline_draws_online_does_not();
    open_follows_the_drawn_chat();
    open_never_displaces_another_screen();
    send_is_taken_only_in_kilns_chat();
    queue_is_bounded_and_ordered();
    managed_ops();
    threads();
    std::printf("chat_offline_test: %d checks passed\n", g_checks);
    return 0;
}
