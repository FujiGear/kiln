// SPDX-License-Identifier: MIT
// Pure host test (lane chat-pad, #44 phase 5): a controller's buttons in the game's chat field (chat_keys.h
// Router::pad). The pad's codes are kiln.ui's (pad_keys.h, KILN_UI_VK_PAD_*): 0x200 + the XInput button's bit.
#include "../chat_keys.h"
#include "../pad_keys.h"
#include <cassert>
#include <cstdio>

namespace {
using kui::chat_keys::Action;
using kui::chat_keys::Router;
constexpr uint32_t kUp = 0x200, kDown = 0x201, kLeft = 0x202, kStart = 0x204, kRS = 0x207, kLB = 0x208, kRB = 0x209,
                   kA = 0x20C, kB = 0x20D, kX = 0x20E, kY = 0x20F, kLT = 0x210, kRT = 0x211;
static_assert(kLB == kui::pad::kVkFirst + 8 && kY == kui::pad::kVkFirst + 15 && kRT == kui::pad::kVkRT);

Action next(Router& r) {
    Action a{};
    return r.take(a) ? a : Action{};
}
}  // namespace

int main() {
    // Not focused: nothing is taken, nothing queued, a keyboard request is refused.
    {
        Router r;
        r.pad_keyboard(true);
        assert(!r.pad(kUp, 0, true) && !r.pad(kY, 0, true) && !r.pad(kRB, 0, true));
        assert(next(r) == Action{} && !r.take_keyboard());
    }
    // History on (the router's default), focused: D-pad Up/Down are Up/Down; releases are never taken.
    {
        Router r;
        r.focus(true);
        assert(r.pad(kUp, 0, true));
        assert(!r.pad(kUp, 0, false));
        assert(r.pad(kDown, 0, true));
        assert(next(r) == Action::Older && next(r) == Action::Newer && next(r) == Action{});
        // A chord (a shoulder or trigger held) stays the game's and the key bindings'.
        assert(!r.pad(kUp, kui::pad::kModLB, true) && !r.pad(kDown, kui::pad::kModRT, true));
        // Every button without a chat meaning stays the game's.
        for (uint32_t vk : {kLeft, kStart, kRS, kA, kX, kLT, kRT, kB, kLB, kRB}) assert(!r.pad(vk, 0, true));
        assert(next(r) == Action{});
        // Y without the pad keyboard: the game's.
        assert(!r.pad(kY, 0, true) && !r.take_keyboard());
        // Keyboard codes are never pad presses.
        assert(!r.pad(0x26, 0, true) && !r.pad(0x09, 0, true));
    }
    // History off: the D-pad is the game's unless the suggestion list is open.
    {
        Router r;
        r.history(false);
        r.focus(true);
        assert(!r.pad(kUp, 0, true) && !r.pad(kDown, 0, true));
        r.completion(true, true, true);
        assert(r.pad(kUp, 0, true) && r.pad(kDown, 0, true));
        assert(next(r) == Action::SelectOlder && next(r) == Action::SelectNewer);
    }
    // Completion: RB/LB only with suggestions (as Tab / Shift+Tab); B only with the list open (as Esc).
    {
        Router r;
        r.focus(true);
        r.completion(true, false, false);
        assert(!r.pad(kRB, 0, true) && !r.pad(kLB, 0, true) && !r.pad(kB, 0, true));
        r.completion(true, true, false);
        assert(r.pad(kRB, 0, true) && r.pad(kLB, 0, true));
        assert(!r.pad(kB, 0, true));  // a closed list: B closes the chat as the game's
        assert(r.pad(kUp, 0, true));  // a passive list leaves history on the D-pad
        assert(next(r) == Action::CompleteNext && next(r) == Action::CompletePrevious && next(r) == Action::Older);
        r.completion(true, true, true);
        assert(r.pad(kB, 0, true) && r.pad(kUp, 0, true) && r.pad(kRB, 0, true));
        assert(next(r) == Action::Dismiss && next(r) == Action::SelectOlder && next(r) == Action::CompleteNext);
        // RB never arms the keyboard's paired-Tab-character guard: a typed Tab afterwards is not swallowed.
        assert(!r.take_tab_character());
        r.completion(false, false, false);  // completion switched off: RB/LB/B are the game's
        assert(!r.pad(kRB, 0, true) && !r.pad(kB, 0, true));
    }
    // Y: one keyboard request per press, only with the pad keyboard on and the field focused; focus loss drops it.
    {
        Router r;
        r.pad_keyboard(true);
        r.focus(true);
        assert(!r.keyboard_pending());
        assert(r.pad(kY, 0, true));
        assert(!r.pad(kY, 0, false));
        assert(r.keyboard_pending());
        assert(r.take_keyboard() && !r.take_keyboard() && !r.keyboard_pending());
        assert(next(r) == Action{});  // not a queued action: the scoped hook takes it
        assert(r.pad(kY, 0, true));
        r.focus(false);
        r.focus(true);
        assert(!r.take_keyboard());  // a request made for an earlier focus never opens a keyboard later
        assert(!r.pad(kY, kui::pad::kModLB, true));
        r.pad_keyboard(false);
        assert(!r.pad(kY, 0, true) && !r.take_keyboard());
    }
    // Ctrl+R search is open: the pad buttons are not taken (its query needs typing).
    {
        Router r;
        r.search_enabled(true);
        r.pad_keyboard(true);
        r.focus(true);
        r.completion(true, true, true);
        assert(r.key('R', 1, true));
        assert(r.searching());
        for (uint32_t vk : {kUp, kDown, kRB, kLB, kB, kY}) assert(!r.pad(vk, 0, true));
        assert(next(r) == Action::SearchStart && next(r) == Action{} && !r.take_keyboard());
    }
    // A stalled UI thread: at most 32 queued actions; a press that cannot be queued is the game's.
    {
        Router r;
        r.focus(true);
        for (int i = 0; i < 32; ++i) assert(r.pad(kUp, 0, true));
        assert(!r.pad(kUp, 0, true));
        int n = 0;
        while (next(r) != Action{}) ++n;
        assert(n == 32);
    }
    std::puts("chat_pad_test: ok");
    return 0;
}
