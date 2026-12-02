// SPDX-License-Identifier: MIT
// kiln.ui: the game's own chat in an offline world (lane chat-offline). What chat_offline.cpp's three mid hooks decide,
// and the lines the HUD chat sends there while they wait for Kiln.Chat. Plain logic, no windows.h, no game pointers
// (host test: tests/chat_offline_test.cpp). Game side: docs/re/chat-input.md "Offline worlds".
//
// In an offline world the client neither draws its HUD chat (the HUD dispatcher's play.online test) nor opens it on
// Enter (the input program's isTextChatEnabled test), and drops a typed line it would send. Kiln changes only where the
// game's code continues at those two tests, and only when the game's own play.online byte says offline; the send in such
// a window is taken by Kiln instead (the game's QueueChatMessage call is skipped), and Kiln.Ui hands the line to
// Kiln.Chat on the world's tick (commands as typed by the local player, other text shown to that player only).
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "services/kiln_hooks.h"
#include "services/kiln_ui.h"

namespace kui::chat_offline {

constexpr size_t kMaxLineBytes = 1024;  // a chat line: the game's field holds 1024 bytes, kiln.chat takes as many
constexpr size_t kMaxQueued = 16;       // lines waiting for the world's tick; more are refused (the tick drains each step)
constexpr int64_t kOpenWindowMs = 500;  // Enter opens the chat when Kiln drew it this recently (the HUD draws each frame)
constexpr int64_t kSessionWindowMs = 1000;  // "offline" is what the game said within this long

// A line Kiln takes from the chat: 1..kMaxLineBytes bytes of valid UTF-8 (no overlong forms, surrogates or values past
// U+10FFFF), no control characters (C0, DEL, C1), and not only spaces.
inline bool valid_line(std::string_view s) {
    if (s.empty() || s.size() > kMaxLineBytes) return false;
    bool visible = false;
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        size_t n = 0;
        if (c < 0x80) cp = c, n = 1;
        else if ((c & 0xE0) == 0xC0) cp = c & 0x1Fu, n = 2;
        else if ((c & 0xF0) == 0xE0) cp = c & 0x0Fu, n = 3;
        else if ((c & 0xF8) == 0xF0) cp = c & 0x07u, n = 4;
        else return false;
        if (i + n > s.size()) return false;
        for (size_t k = 1; k < n; ++k) {
            const auto t = static_cast<unsigned char>(s[i + k]);
            if ((t & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (t & 0x3Fu);
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000)) return false;  // overlong
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp < 0xA0)) return false;
        if (cp != ' ') visible = true;
        i += n;
    }
    return visible;
}

// Where a line came from. Only Typed exists: a line the player sent in the chat field (history keeps those itself, in
// chat_input_probe.cpp). Another source (a clicked line's "run", issue #44 phase 3) would get its own value here.
enum class Origin : uint32_t { Typed = 1 };

struct Line {
    std::string text;
    Origin origin = Origin::Typed;
};

enum class Push { Queued, Invalid, Full, NotReady };

// The state the hooks share. gate() and takes_send() run on the game's UI thread, open() in the client's input program
// (the same main thread), ready() and take() on the world's tick, enable() once at install; everything is atomic or
// under the queue's lock, so no thread order is assumed.
class Offline {
public:
    // Install: the feature is qualified on this build and the player's switch is on.
    void enable(bool on) { enabled_.store(on, std::memory_order_release); }
    bool enabled() const { return enabled_.load(std::memory_order_acquire); }

    // Kiln.Ui, from the world's tick: Kiln.Chat can take a line now (the local player is in the world's chat).
    void ready(bool on) { ready_.store(on, std::memory_order_release); }
    bool is_ready() const { return ready_.load(std::memory_order_acquire); }

    // The HUD dispatcher's play.online test, every HUD frame that does not hide the chat. read: the byte could be read;
    // online: its value (0 = an offline session). True: Kiln draws the chat (go on at the screen test). An online
    // session, a byte that could not be read, Kiln off or not ready: false, and the game's own test runs.
    bool gate(bool read, uint8_t online, bool chat_screen, int64_t now_ms) {
        if (read) (online ? online_ms_ : offline_ms_).store(now_ms, std::memory_order_release);
        const bool draw = read && online == 0 && chat_screen && enabled() && is_ready();
        drawn_.store(draw, std::memory_order_release);
        if (draw) drawn_ms_.store(now_ms, std::memory_order_release);
        return draw;
    }

    // The open action's isTextChatEnabled test (Enter, only when it was pressed). True: open the chat, because Kiln
    // drew it in the last HUD frame, of an offline session, within kOpenWindowMs. Otherwise the game's own test runs
    // (online: it opens).
    bool open(int64_t now_ms) const {
        if (!enabled() || !is_ready() || !drawn_.load(std::memory_order_acquire)) return false;
        const int64_t drawn = drawn_ms_.load(std::memory_order_acquire);
        return drawn != kNever && now_ms >= drawn && now_ms - drawn <= kOpenWindowMs;
    }

    // HudChatWindow's send: Kiln takes the line when this frame's chat window is Kiln's (the gate drew it).
    bool takes_send() const { return drawn_.load(std::memory_order_acquire); }

    // The game said "offline session" more recently than "online", within kSessionWindowMs. Kiln knows it only while
    // the HUD runs the chat's test (not with the player's "hide text chat" option on).
    bool offline_session(int64_t now_ms) const {
        const int64_t off = offline_ms_.load(std::memory_order_acquire), on = online_ms_.load(std::memory_order_acquire);
        return off != kNever && now_ms >= off && now_ms - off <= kSessionWindowMs && (on == kNever || off > on);
    }

    // A line the chat sent (UI thread). Refused when not valid, when Kiln.Chat cannot take it now, or when kMaxQueued are
    // waiting; a refused line is dropped (offline the game would not send it either).
    Push push(std::string_view text, Origin origin) {
        if (!valid_line(text)) return Push::Invalid;
        if (!is_ready()) return Push::NotReady;
        std::lock_guard lock(mu_);
        if (queue_.size() >= kMaxQueued) return Push::Full;
        queue_.push_back(Line{std::string(text), origin});
        return Push::Queued;
    }

    // The oldest waiting line (world tick). *left: lines still waiting after it.
    bool take(Line* out, size_t* left) {
        std::lock_guard lock(mu_);
        if (queue_.empty()) {
            if (left) *left = 0;
            return false;
        }
        *out = std::move(queue_.front());
        queue_.pop_front();
        if (left) *left = queue_.size();
        return true;
    }

    size_t pending() const {
        std::lock_guard lock(mu_);
        return queue_.size();
    }

    // A world's end or a reset: nothing waits for a world that is gone.
    void clear() {
        std::lock_guard lock(mu_);
        queue_.clear();
    }

private:
    static constexpr int64_t kNever = std::numeric_limits<int64_t>::min();
    std::atomic<bool> enabled_{false}, ready_{false}, drawn_{false};
    std::atomic<int64_t> drawn_ms_{kNever}, offline_ms_{kNever}, online_ms_{kNever};
    mutable std::mutex mu_;
    std::deque<Line> queue_;
};

// ---- the three mid hooks (chat_offline.cpp installs them; sigdb chatui.json, feature chat.ui.offline) ----
// Where the game's code goes on when Kiln acts, and the play.online byte's place in play: all from sigdb, per build.
struct Sites {
    uintptr_t gate_resume = 0;  // chatui/HudChatGateOpen: the dispatcher's screen test after its play.online je
    uintptr_t open_resume = 0;  // chatui/ChatOpenGateOpen: the input program's request for HUD screen TextChat
    uintptr_t send_return = 0;  // chatui/HudSendReturn: the HUD's `test al, al` after QueueChatMessage
    uintptr_t online = 0;       // chatui/play.online: play + this, the game's "online session" byte
    uintptr_t hud_screen = 0;   // chatui/play.hud_screen: the current screen, not a cached UI snapshot
    // The HUD dispatcher's screen test subtracts first, step1 and step2, then compares with step3. Capture those
    // immediates, not compiled-in screen numbers; the four accepted screens are their cumulative sums.
    std::array<uint8_t, 4> screen_steps{};
};

// Reads of game memory: SEH-guarded in chat_offline.cpp, a fake in the test. read_line reads the {char* data, u64
// length} at `slice` and copies at most kMaxLineBytes bytes (false: unreadable or longer).
struct Hooks {
    bool (*read_byte)(uintptr_t at, uint8_t* out);
    bool (*read_line)(uintptr_t slice, std::string* out);
};

inline bool chat_screen(const Sites& s, const Hooks& h, uintptr_t play) {
    uint8_t screen = 0;
    if (!h.read_byte(play + s.hud_screen, &screen)) return false;
    unsigned allowed = 0;
    for (const auto step : s.screen_steps) {
        allowed += step;
        if (screen == allowed) return true;
    }
    return false;
}

// chatui/HudChatGate, at the dispatcher's `cmp byte [rax+play.online], bl` (rax = play). Offline and Kiln ready: go on
// at the screen test, but record "drew it" only if that test will actually draw chat. A different screen must not renew
// the 500 ms open window merely because the dispatcher reached this earlier online test.
inline void on_gate(Offline& o, const Sites& s, const Hooks& h, KilnRegisters& r, int64_t now_ms) {
    uint8_t online = 1;
    const bool read = r.rax >= 0x10000 && h.read_byte(r.rax + s.online, &online);  // kiln-game-value: not a game value: the lowest valid user address
    const bool visible = read && online == 0 && chat_screen(s, h, r.rax);
    if (o.gate(read, online, visible, now_ms)) r.rip = s.gate_resume;
}

// chatui/ChatOpenGate, at the input program's `cmp byte [rbp+..], 0` of isTextChatEnabled, reached only when the open
// action (Enter) was pressed (r15 = current play). The last draw alone is not permission: a screen or session may have
// changed before the next HUD frame. Recheck both bytes now; otherwise leave all registers and the game's test alone.
inline void on_open(const Offline& o, const Sites& s, const Hooks& h, KilnRegisters& r, int64_t now_ms) {
    uint8_t online = 1;
    if (o.open(now_ms) && r.r15 >= 0x10000 && h.read_byte(r.r15 + s.online, &online) && online == 0 &&  // kiln-game-value: not a game value: the lowest valid user address
        chat_screen(s, h, r.r15)) r.rip = s.open_resume;
}

// chatui/HudSendCall, at HudChatWindow's `call QueueChatMessage` (rdx = &{data, length} of the line). In the chat Kiln
// drew offline the call is skipped: the line goes to Kiln's queue, and al tells the HUD what happened (1: taken, the
// field clears with the send sound; 0: refused, no sound). Either way the HUD closes the chat, as after any send.
// No value: an online chat, the game's own send.
inline std::optional<Push> on_send(Offline& o, const Sites& s, const Hooks& h, KilnRegisters& r) {
    if (!o.takes_send()) return std::nullopt;
    std::string line;
    const Push pushed = h.read_line(r.rdx, &line) ? o.push(line, Origin::Typed) : Push::Invalid;
    r.rax = pushed == Push::Queued ? 1 : 0;
    r.rip = s.send_return;
    return pushed;
}

// ---- Kiln.Ui's private ops on kiln.ui's internal chat_search slot (KilnUiChatSearch; native plugins are refused) ----
//  4 ready:  active (in) = Kiln.Chat can take a line now. Out: field 1 (offline chat installed), revision 1 when the game
//            said "offline session" within kSessionWindowMs, total = lines waiting.
//  5 take:   the oldest waiting line: count 1, lines[0] its bytes (NUL-terminated), query_len its length, index its
//            Origin; count 0 when none. total = lines still waiting.
// KILN_ERR_UNAVAILABLE: not installed (the build is not qualified, the player's switch is off).
inline bool is_offline_op(uint32_t op) { return op == 4 || op == 5; }

inline KilnResult chat_io(Offline& o, KilnUiChatSearch* io, bool installed, int64_t now_ms) {
    if (!io || io->size < sizeof(KilnUiChatSearch)) return KILN_ERR_INVALID_ARGUMENT;
    if (!is_offline_op(io->operation)) return KILN_ERR_INVALID_ARGUMENT;
    if (!installed) return KILN_ERR_UNAVAILABLE;
    if (io->operation == 4) {
        o.ready(io->active != 0);
        io->field = 1;
        io->revision = o.offline_session(now_ms) ? 1u : 0u;
        io->total = static_cast<uint32_t>(o.pending());
        return KILN_OK;
    }
    static_assert(sizeof(io->lines[0]) > kMaxLineBytes, "a line and its NUL fit lines[0]");
    Line line;
    size_t left = 0;
    io->count = 0;
    io->query_len = 0;
    std::memset(io->lines[0], 0, sizeof io->lines[0]);
    if (o.take(&line, &left) && line.text.size() <= kMaxLineBytes) {
        std::memcpy(io->lines[0], line.text.data(), line.text.size());
        io->query_len = static_cast<uint32_t>(line.text.size());
        io->index = static_cast<uint32_t>(line.origin);
        io->count = 1;
    }
    io->total = static_cast<uint32_t>(left);
    return KILN_OK;
}

}  // namespace kui::chat_offline
