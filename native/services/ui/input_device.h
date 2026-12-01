// SPDX-License-Identifier: MIT
// kiln.ui: the device the player used last, the controller glyph family, and the pad as Kiln's screens navigate with it
// (0.2.0-dev.32.2, the game-look UI's controller lane). Plain logic: input.cpp feeds it from the window's messages and raw
// records and from the game's XInputGetState polls, and fills kiln.ui.widgets' input snapshot (KilnUiWidgetsInput,
// kiln_ui_widgets.h) from it once per overlay frame; tests/input_device_test.cpp checks it on the host.
//  - Last device: keyboard and mouse until a controller is used. A controller counts as used when one of its buttons or
//    triggers goes down or a stick goes past half its travel: rising edges only, so a button held while the mouse moves
//    does not take the device back. Keyboard and mouse take it back with a key press (not an auto-repeat), a mouse button,
//    a wheel turn, or 8 pixels of mouse travel within half a second (a nudged desk does not). Releases never count.
//  - Glyphs: the player's setting (Auto, Xbox, PlayStation, Switch). Auto shows what was detected, else Xbox. XInput cannot
//    tell a PlayStation pad behind Steam Input from an Xbox pad; the game's own choice is keen::ControllerButtonStyle
//    (Xbox 0, Playstation 1, NintendoSwitch 2), a byte at +0x19 of keen::g38_options::common::user::InputSettingsGamepad
//    (its field controllerButtonStyle; held by InputSettingsGamepadAndKeyboardMouse.gamepad at +0x34 and
//    InputSettingsGamepadOnly.gamepad at +0x4): from_game_style maps it. Finding the live settings object is not done yet.
//  - Navigation (Kiln's screens, ImGui's gamepad navigation): the left stick works like the D-pad, one direction at a time
//    (the stronger axis), pressed past 0.5 of its travel and released under 0.35 so a stick held near the threshold does
//    not flicker. The right stick scrolls: Dear ImGui 1.93 scrolls the focused window by its "left stick" keys, so the
//    right stick goes there, squared (fine control near the centre, full speed at full tilt).
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "pad_keys.h"
#include "pad_slots.h"
#include "pad_view.h"
#include "services/kiln_ui_widgets.h"

namespace kui::device {

using kiln::ui::PadState;

constexpr float kPadActive = 0.5f;           // a stick past half its travel is the controller in use
constexpr uint32_t kPointerTravel = 8;       // pixels (raw counts) of mouse travel ...
constexpr uint64_t kPointerWindowMs = 500;   // ... within this long take the device back for keyboard and mouse
constexpr float kNavPress = 0.5f, kNavRelease = 0.35f;

// XInput's button bits (XINPUT_GAMEPAD wButtons)
constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010, kBack = 0x0020,
                   kL3 = 0x0040, kR3 = 0x0080, kLB = 0x0100, kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000,
                   kY = 0x8000;
constexpr uint32_t kLeftStickActive = 1u << 20, kRightStickActive = 1u << 21;

inline bool past(int16_t x, int16_t y, int dead, float amount) {
    float fx = 0, fy = 0;
    pad::stick(x, y, dead, &fx, &fy);
    return fx * fx + fy * fy >= amount * amount;
}

/** What of a poll counts for "the controller is in use": pad_keys.h held() bits (buttons, and LT / RT from a pull of 30),
 *  kLeftStickActive / kRightStickActive for a stick past half its travel. */
inline uint32_t activity_bits(const PadState& raw) {
    const PadState s = kiln::ui::settle(raw);
    uint32_t bits = pad::held(s.buttons, s.lt, s.rt);
    if (past(s.lx, s.ly, kiln::ui::kLeftDeadZone, kPadActive)) bits |= kLeftStickActive;
    if (past(s.rx, s.ry, kiln::ui::kRightDeadZone, kPadActive)) bits |= kRightStickActive;
    return bits;
}

/** The device the player used last (KILN_UI_DEVICE_*). Not thread-safe: input.cpp holds its mutex. */
class LastDevice {
public:
    uint32_t device() const { return device_; }
    uint64_t changes() const { return changes_; }

    /** One poll of controller `user` (0..3), as the pad reads before Kiln hides anything. True: it took the device. */
    bool pad_poll(unsigned user, const PadState& s) {
        if (user >= 4) return false;
        const uint32_t now = activity_bits(s);
        const uint32_t rising = now & ~prev_[user];
        prev_[user] = now;
        if (!rising) return false;
        since_ = 0;  // the pad in use: mouse travel from before counts no more
        travel_ = 0;
        return set(KILN_UI_DEVICE_GAMEPAD);
    }
    /** Controller `user` is gone (its poll failed): what it held is up, so it counts again when it comes back held. */
    void pad_lost(unsigned user) {
        if (user < 4) prev_[user] = 0;
    }
    /** A key press (repeat: an auto-repeat, which never counts), a mouse button or a wheel turn. True: it took the device. */
    bool press(bool repeat = false) { return !repeat && set(KILN_UI_DEVICE_KEYBOARD); }
    /** Relative mouse motion. True: kPointerTravel within kPointerWindowMs of the first motion took the device. */
    bool motion(int32_t dx, int32_t dy, uint64_t now_ms) {
        if (device_ == KILN_UI_DEVICE_KEYBOARD) return false;
        if (since_ == 0 || now_ms < since_ || now_ms - since_ > kPointerWindowMs) {
            since_ = now_ms ? now_ms : 1;
            travel_ = 0;
        }
        const uint64_t step = static_cast<uint64_t>(std::llabs(dx)) + static_cast<uint64_t>(std::llabs(dy));
        travel_ = travel_ + step > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(travel_ + step);
        return travel_ >= kPointerTravel && set(KILN_UI_DEVICE_KEYBOARD);
    }

private:
    bool set(uint32_t d) {
        if (device_ == d) return false;
        device_ = d;
        ++changes_;
        since_ = 0;
        travel_ = 0;
        return true;
    }
    uint32_t device_ = KILN_UI_DEVICE_KEYBOARD;
    uint64_t changes_ = 0;
    uint32_t prev_[4]{};
    uint64_t since_ = 0;
    uint32_t travel_ = 0;
};

/** The left stick as a D-pad direction for ImGui's navigation (kUp / kDown / kLeft / kRight, or 0). Feed it the followed
 *  pad's settled state at each change; render thread only. */
class NavStick {
public:
    uint16_t step(int16_t lx, int16_t ly) {
        float x = 0, y = 0;
        pad::stick(lx, ly, kiln::ui::kLeftDeadZone, &x, &y);
        if (dir_ && along(dir_, x, y) >= kNavRelease) return dir_;
        dir_ = 0;
        const bool horizontal = std::fabs(x) > std::fabs(y);
        const float m = horizontal ? std::fabs(x) : std::fabs(y);
        if (m >= kNavPress) dir_ = horizontal ? (x < 0 ? kLeft : kRight) : (y > 0 ? kUp : kDown);
        return dir_;
    }
    uint16_t dir() const { return dir_; }
    void reset() { dir_ = 0; }

private:
    static float along(uint16_t d, float x, float y) { return d == kUp ? y : d == kDown ? -y : d == kLeft ? -x : x; }
    uint16_t dir_ = 0;
};

/** The right stick as ImGui's four scroll keys (0..1 each): after the radial dead zone, squared. */
struct Scroll {
    float left = 0, right = 0, up = 0, down = 0;
};
inline Scroll scroll_of(int16_t rx, int16_t ry) {
    float x = 0, y = 0;
    pad::stick(rx, ry, kiln::ui::kRightDeadZone, &x, &y);
    const float m = std::sqrt(x * x + y * y);
    Scroll s;
    if (m <= 0) return s;
    const float k = m;  // each component times the length: the direction kept, the length squared
    s.left = x < 0 ? -x * k : 0;
    s.right = x > 0 ? x * k : 0;
    s.up = y > 0 ? y * k : 0;
    s.down = y < 0 ? -y * k : 0;
    return s;
}

// ---- glyphs ----

/** A setting (KILN_UI_PAD_GLYPHS_*) as stored: anything else is not one (input.cpp refuses it). */
constexpr bool valid_setting(uint32_t v) { return v <= KILN_UI_PAD_GLYPHS_SWITCH; }
/** keen::ControllerButtonStyle (Xbox 0, Playstation 1, NintendoSwitch 2) as KILN_UI_PAD_GLYPHS_*; anything else: AUTO (unknown). */
constexpr uint32_t from_game_style(uint32_t style) { return style <= 2 ? style + 1 : uint32_t{KILN_UI_PAD_GLYPHS_AUTO}; }
/** The family hints draw: the setting, else (Auto) what was detected (KILN_UI_PAD_GLYPHS_AUTO: nothing), else Xbox. */
constexpr uint32_t resolve(uint32_t setting, uint32_t detected) {
    if (setting >= KILN_UI_PAD_GLYPHS_XBOX && setting <= KILN_UI_PAD_GLYPHS_SWITCH) return setting;
    if (detected >= KILN_UI_PAD_GLYPHS_XBOX && detected <= KILN_UI_PAD_GLYPHS_SWITCH) return detected;
    return KILN_UI_PAD_GLYPHS_XBOX;
}

// ---- kiln.ui.widgets' input snapshot ----

/** A pad's buttons (XInput bits, triggers from a pull of 30) as KILN_UI_PAD_* bits. */
inline uint32_t pad_held(const PadState& p) {
    struct Map {
        uint16_t xinput;
        uint32_t bit;
    };
    static constexpr Map kMap[] = {
        {kA, KILN_UI_PAD_A},         {kB, KILN_UI_PAD_B},         {kX, KILN_UI_PAD_X},         {kY, KILN_UI_PAD_Y},
        {kLB, KILN_UI_PAD_LB},       {kRB, KILN_UI_PAD_RB},       {kUp, KILN_UI_PAD_UP},       {kDown, KILN_UI_PAD_DOWN},
        {kLeft, KILN_UI_PAD_LEFT},   {kRight, KILN_UI_PAD_RIGHT}, {kStart, KILN_UI_PAD_START}, {kBack, KILN_UI_PAD_BACK},
        {kL3, KILN_UI_PAD_LSTICK},   {kR3, KILN_UI_PAD_RSTICK},
    };
    uint32_t out = 0;
    for (const Map& m : kMap)
        if (p.buttons & m.xinput) out |= m.bit;
    if (p.lt >= pad::kTrigger) out |= KILN_UI_PAD_LT;
    if (p.rt >= pad::kTrigger) out |= KILN_UI_PAD_RT;
    return out;
}

/** What one overlay frame knows. `pad`: the followed controller as Kiln's screens read it (settled, a press a key binding
 *  kept hidden), all zero while Kiln does not have the input. */
struct Facts {
    uint32_t device = KILN_UI_DEVICE_KEYBOARD;
    uint32_t glyph_setting = KILN_UI_PAD_GLYPHS_AUTO;
    uint32_t detected = KILN_UI_PAD_GLYPHS_AUTO;  // the detected family, AUTO: none
    uint32_t flags = 0;                       // KILN_UI_INPUT_*
    PadState pad{};
    uint64_t frame = 0, device_frame = 0;
};

/** The snapshot of `f` (the whole v1 struct, size set). */
inline void fill(const Facts& f, KilnUiWidgetsInput* out) {
    std::memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->device = f.device == KILN_UI_DEVICE_GAMEPAD ? KILN_UI_DEVICE_GAMEPAD : KILN_UI_DEVICE_KEYBOARD;
    out->glyph_setting = valid_setting(f.glyph_setting) ? f.glyph_setting : uint32_t{KILN_UI_PAD_GLYPHS_AUTO};
    out->glyphs = resolve(out->glyph_setting, f.detected);
    out->flags = f.flags;
    out->left_trigger = pad::trigger(f.pad.lt);
    out->right_trigger = pad::trigger(f.pad.rt);
    pad::stick(f.pad.rx, f.pad.ry, kiln::ui::kRightDeadZone, &out->right_stick_x, &out->right_stick_y);
    out->pad_held = pad_held(f.pad);
    out->frame = f.frame;
    out->device_frame = f.device_frame;
}

/** The pad Dear ImGui was given (feed_pad), which is also the snapshot's: one read of the polls per frame for both. A
 *  second read for the snapshot could see a poll that came in between: B held in the snapshot a frame before ImGui's B
 *  key, and a host that reads both (the Kiln shell's Back) acted on one press twice. Render thread. */
class FedPad {
public:
    /** The followed pad this frame. True: it differs from what ImGui has (feed it); false: ImGui has it already. */
    bool take(const PadState& p) {
        if (any_ && std::memcmp(&p, &fed_, sizeof p) == 0) return false;
        fed_ = p;
        any_ = true;
        return true;
    }
    /** Kiln let go of the input: the next capture feeds ImGui afresh. */
    void reset() {
        fed_ = {};
        any_ = false;
    }
    /** The snapshot's pad: what ImGui has while Kiln feeds it (`feeding`), else an idle pad. */
    PadState snapshot(bool feeding) const { return feeding && any_ ? fed_ : PadState{}; }

private:
    PadState fed_{};
    bool any_ = false;
};

/** device_frame: the overlay frame the latched device last changed (0 until it first does). Render thread. */
class Latch {
public:
    uint64_t frame(uint64_t frame_no, uint32_t device) {
        if (device != device_) {
            device_ = device;
            changed_ = frame_no;
        }
        return changed_;
    }

private:
    uint32_t device_ = KILN_UI_DEVICE_KEYBOARD;
    uint64_t changed_ = 0;
};

}  // namespace kui::device
