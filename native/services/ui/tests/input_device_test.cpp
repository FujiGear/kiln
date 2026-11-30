// The device the player used last, the controller glyph family, the left stick as the D-pad, the right stick as scroll
// keys and kiln.ui.widgets' input snapshot (input_device.h, 0.2.0-dev.32.2). Built and run by tests/run.sh (g++, sanitizers).
#include "../input_device.h"

#include <cstdio>
#include <cstdlib>

using kui::device::Facts;
using kui::device::LastDevice;
using kui::device::NavStick;
using kiln::ui::PadState;

static int failures = 0;
static int checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++checks;                                                                        \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                  \
        }                                                                                \
    } while (0)

static PadState pad(uint16_t buttons = 0, int16_t lx = 0, int16_t ly = 0, int16_t rx = 0, int16_t ry = 0, uint8_t lt = 0,
                    uint8_t rt = 0) {
    PadState s{};
    s.buttons = buttons;
    s.lx = lx;
    s.ly = ly;
    s.rx = rx;
    s.ry = ry;
    s.lt = lt;
    s.rt = rt;
    return s;
}

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
    using namespace kui::device;
    static_assert(KILN_UI_DEVICE_KEYBOARD == 0 && KILN_UI_DEVICE_GAMEPAD == 1, "the header's device values");
    static_assert(KILN_UI_PAD_GLYPHS_AUTO == 0 && KILN_UI_PAD_GLYPHS_XBOX == 1 && KILN_UI_PAD_GLYPHS_PLAYSTATION == 2 &&
                      KILN_UI_PAD_GLYPHS_SWITCH == 3,
                  "the header's glyph values");

    // ---- the last device ----
    // keyboard and mouse until a controller is used
    {
        LastDevice d;
        CHECK(d.device() == KILN_UI_DEVICE_KEYBOARD && d.changes() == 0);
        CHECK(!d.pad_poll(0, pad()));  // an idle pad is no use
        CHECK(d.device() == KILN_UI_DEVICE_KEYBOARD);
        CHECK(d.pad_poll(0, pad(kA)));  // A goes down
        CHECK(d.device() == KILN_UI_DEVICE_GAMEPAD && d.changes() == 1);
        CHECK(!d.pad_poll(0, pad(kA)));  // still held: nothing new
        CHECK(d.press());                // a key press takes it back
        CHECK(d.device() == KILN_UI_DEVICE_KEYBOARD && d.changes() == 2);
        CHECK(!d.press());               // already the keyboard's
    }
    // a button held while the mouse takes over does not take the device back; its next press does
    {
        LastDevice d;
        d.pad_poll(1, pad(kLB));
        CHECK(d.device() == KILN_UI_DEVICE_GAMEPAD);
        CHECK(d.press());
        CHECK(!d.pad_poll(1, pad(kLB)));
        CHECK(d.device() == KILN_UI_DEVICE_KEYBOARD);
        CHECK(!d.pad_poll(1, pad()));       // released: no
        CHECK(d.pad_poll(1, pad(kLB)));     // pressed again: yes
    }
    // auto-repeats never count: a key held from play does not fight the pad
    {
        LastDevice d;
        d.pad_poll(0, pad(kB));
        CHECK(!d.press(true));
        CHECK(d.device() == KILN_UI_DEVICE_GAMEPAD);
    }
    // the triggers count from a pull of 30, the sticks past half their travel (not their dead zone)
    {
        LastDevice d;
        CHECK(!d.pad_poll(0, pad(0, 0, 0, 0, 0, 29, 0)));
        CHECK(d.pad_poll(0, pad(0, 0, 0, 0, 0, 30, 0)));
        CHECK(d.press());
        CHECK(!d.pad_poll(2, pad(0, 12000, 0)));        // past the dead zone, short of half
        CHECK(d.pad_poll(2, pad(0, 0, 24000)));          // left stick up, past half
        CHECK(d.press());
        CHECK(!d.pad_poll(2, pad(0, 0, 24000)));         // still tilted: not new
        CHECK(d.pad_poll(2, pad(0, 0, 24000, -26000)));  // the right stick too: new
    }
    // a stick that drifts near the threshold: activity_bits sees past-half only
    {
        CHECK(activity_bits(pad()) == 0);
        CHECK(activity_bits(pad(0, 0, 0, 0, 0, 255, 255)) == (kui::pad::kBitLT | kui::pad::kBitRT));
        CHECK(activity_bits(pad(0, 20000, 20000)) == kLeftStickActive);  // diagonal: the length counts
        CHECK(activity_bits(pad(0, 0, 0, 0, -32768)) == kRightStickActive);
        CHECK((activity_bits(pad(kA | kStart)) & 0xFFFFu) == (kA | kStart));
    }
    // an unplugged pad: what it held is up, so it counts again when it comes back held
    {
        LastDevice d;
        d.pad_poll(3, pad(kY));
        d.press();
        d.pad_lost(3);
        CHECK(d.pad_poll(3, pad(kY)));
        d.pad_lost(7);  // ignored
        CHECK(!d.pad_poll(4, pad(kY)));  // users past 3 are ignored
    }
    // mouse travel: 8 pixels within half a second take the device back, a slow drift does not
    {
        LastDevice d;
        CHECK(!d.motion(50, 0, 1000));  // already the keyboard's: nothing to do
        d.pad_poll(0, pad(kA));
        CHECK(!d.motion(3, 0, 1000));
        CHECK(!d.motion(0, -4, 1100));
        CHECK(d.motion(1, 0, 1200));  // 8 in 200 ms
        CHECK(d.device() == KILN_UI_DEVICE_KEYBOARD);
        d.pad_poll(0, pad());
        d.pad_poll(0, pad(kA));
        for (uint64_t t = 2000; t < 8000; t += 200) CHECK(!d.motion(1, 1, t));  // 2 px every 200 ms: 6 per window
        CHECK(d.device() == KILN_UI_DEVICE_GAMEPAD);
        CHECK(d.motion(-40, 0, 8100));  // one big move
        // the travel starts over after the pad takes the device: an old 7 px does not finish with 1 px later
        d.pad_poll(0, pad());
        d.pad_poll(0, pad(kA));
        CHECK(!d.motion(7, 0, 9000));
        d.pad_poll(0, pad());
        d.pad_poll(0, pad(kA));
        CHECK(!d.motion(1, 0, 9100));
        CHECK(d.device() == KILN_UI_DEVICE_GAMEPAD);
        // a clock that goes backwards starts a new window rather than wrapping
        CHECK(!d.motion(5, 0, 50));
        CHECK(d.motion(5, 0, 60));
    }
    // huge deltas saturate instead of wrapping
    {
        LastDevice d;
        d.pad_poll(0, pad(kA));
        CHECK(d.motion(INT32_MIN, INT32_MIN, 10));
    }

    // ---- the left stick as the D-pad ----
    {
        NavStick n;
        CHECK(n.step(0, 0) == 0);
        CHECK(n.step(0, 12000) == 0);           // past the dead zone, short of 0.5
        CHECK(n.step(0, 24000) == kUp);         // up past 0.5
        CHECK(n.step(0, 18500) == kUp);         // 0.43: under 0.5, over 0.35: still up (no flicker)
        CHECK(n.step(0, 11000) == 0);           // under 0.35: released
        CHECK(n.step(-30000, 0) == kLeft);
        CHECK(n.step(30000, 0) == kRight);      // straight across: the new direction at once
        CHECK(n.step(0, -30000) == kDown);
        CHECK(n.step(20000, -15000) == kDown);  // the held direction stays while it is above 0.35, even when another grows
        n.reset();
        CHECK(n.step(20000, -15000) == kRight);  // fresh: the stronger axis wins
        CHECK(n.dir() == kRight);
        n.reset();
        CHECK(n.step(20000, 20000) == kUp);      // an exact diagonal: vertical (rows are the common move)
    }

    // ---- the right stick as scroll keys ----
    {
        const Scroll none = scroll_of(0, 0);
        CHECK(none.left == 0 && none.right == 0 && none.up == 0 && none.down == 0);
        const Scroll inside = scroll_of(8000, 0);  // inside the right stick's dead zone (8689)
        CHECK(inside.right == 0);
        const Scroll full = scroll_of(0, 32767);
        CHECK(near(full.up, 1.0f) && full.down == 0 && full.left == 0 && full.right == 0);
        const Scroll down = scroll_of(0, -32768);
        CHECK(near(down.down, 1.0f) && down.up == 0);
        // half way past the dead zone: a quarter of the speed (squared)
        const int16_t half = static_cast<int16_t>(kiln::ui::kRightDeadZone + (32767 - kiln::ui::kRightDeadZone) / 2);
        const Scroll h = scroll_of(half, 0);
        CHECK(std::fabs(h.right - 0.25f) < 0.01f && h.left == 0);
        const Scroll l = scroll_of(-half, 0);
        CHECK(std::fabs(l.left - 0.25f) < 0.01f && l.right == 0);
    }

    // ---- glyphs ----
    {
        CHECK(valid_setting(KILN_UI_PAD_GLYPHS_AUTO) && valid_setting(KILN_UI_PAD_GLYPHS_SWITCH) && !valid_setting(4));
        CHECK(!valid_setting(0xFFFFFFFFu));
        CHECK(from_game_style(0) == KILN_UI_PAD_GLYPHS_XBOX);
        CHECK(from_game_style(1) == KILN_UI_PAD_GLYPHS_PLAYSTATION);
        CHECK(from_game_style(2) == KILN_UI_PAD_GLYPHS_SWITCH);
        CHECK(from_game_style(3) == KILN_UI_PAD_GLYPHS_AUTO && from_game_style(255) == KILN_UI_PAD_GLYPHS_AUTO);
        // the setting wins; Auto takes what was detected; nothing detected: Xbox
        CHECK(resolve(KILN_UI_PAD_GLYPHS_PLAYSTATION, KILN_UI_PAD_GLYPHS_SWITCH) == KILN_UI_PAD_GLYPHS_PLAYSTATION);
        CHECK(resolve(KILN_UI_PAD_GLYPHS_XBOX, KILN_UI_PAD_GLYPHS_PLAYSTATION) == KILN_UI_PAD_GLYPHS_XBOX);
        CHECK(resolve(KILN_UI_PAD_GLYPHS_AUTO, KILN_UI_PAD_GLYPHS_SWITCH) == KILN_UI_PAD_GLYPHS_SWITCH);
        CHECK(resolve(KILN_UI_PAD_GLYPHS_AUTO, KILN_UI_PAD_GLYPHS_AUTO) == KILN_UI_PAD_GLYPHS_XBOX);
        CHECK(resolve(KILN_UI_PAD_GLYPHS_AUTO, 9) == KILN_UI_PAD_GLYPHS_XBOX);
        CHECK(resolve(9, KILN_UI_PAD_GLYPHS_PLAYSTATION) == KILN_UI_PAD_GLYPHS_PLAYSTATION);  // a bad setting is Auto
        static_assert(resolve(KILN_UI_PAD_GLYPHS_SWITCH, 0) == KILN_UI_PAD_GLYPHS_SWITCH, "constexpr");
    }

    // ---- the snapshot ----
    // every XInput button lands on its own KILN_UI_PAD_* bit
    {
        CHECK(pad_held(pad()) == 0);
        CHECK(pad_held(pad(kA)) == KILN_UI_PAD_A);
        CHECK(pad_held(pad(kB)) == KILN_UI_PAD_B);
        CHECK(pad_held(pad(kX)) == KILN_UI_PAD_X);
        CHECK(pad_held(pad(kY)) == KILN_UI_PAD_Y);
        CHECK(pad_held(pad(kLB)) == KILN_UI_PAD_LB);
        CHECK(pad_held(pad(kRB)) == KILN_UI_PAD_RB);
        CHECK(pad_held(pad(kUp)) == KILN_UI_PAD_UP);
        CHECK(pad_held(pad(kDown)) == KILN_UI_PAD_DOWN);
        CHECK(pad_held(pad(kLeft)) == KILN_UI_PAD_LEFT);
        CHECK(pad_held(pad(kRight)) == KILN_UI_PAD_RIGHT);
        CHECK(pad_held(pad(kStart)) == KILN_UI_PAD_START);
        CHECK(pad_held(pad(kBack)) == KILN_UI_PAD_BACK);
        CHECK(pad_held(pad(kL3)) == KILN_UI_PAD_LSTICK);
        CHECK(pad_held(pad(kR3)) == KILN_UI_PAD_RSTICK);
        CHECK(pad_held(pad(0, 0, 0, 0, 0, 29, 30)) == KILN_UI_PAD_RT);
        CHECK(pad_held(pad(0xF3FF, 0, 0, 0, 0, 255, 255)) == 0xFFFFu);  // all 16
        CHECK(pad_held(pad(0x0C00)) == 0);                                // XInput's unused bits 10, 11
    }
    {
        Facts f;
        f.device = KILN_UI_DEVICE_GAMEPAD;
        f.glyph_setting = KILN_UI_PAD_GLYPHS_AUTO;
        f.detected = KILN_UI_PAD_GLYPHS_PLAYSTATION;
        f.flags = KILN_UI_INPUT_LIVE | KILN_UI_INPUT_PAD_CONNECTED;
        f.pad = pad(kA | kRB, 0, 0, 0, 32767, 255, 0);
        f.frame = 42;
        f.device_frame = 40;
        KilnUiWidgetsInput in;
        std::memset(&in, 0xAB, sizeof in);
        fill(f, &in);
        CHECK(in.size == sizeof(KilnUiWidgetsInput) && in.size == 88);
        CHECK(in.device == KILN_UI_DEVICE_GAMEPAD);
        CHECK(in.glyphs == KILN_UI_PAD_GLYPHS_PLAYSTATION && in.glyph_setting == KILN_UI_PAD_GLYPHS_AUTO);
        CHECK(in.flags == (KILN_UI_INPUT_LIVE | KILN_UI_INPUT_PAD_CONNECTED));
        CHECK(near(in.left_trigger, 1.0f) && in.right_trigger == 0);
        CHECK(in.right_stick_x == 0 && near(in.right_stick_y, 1.0f));  // up positive
        CHECK(in.pad_held == (KILN_UI_PAD_A | KILN_UI_PAD_RB | KILN_UI_PAD_LT));
        CHECK(in.frame == 42 && in.device_frame == 40);
        bool zero = true;
        for (uint32_t r : in.reserved) zero = zero && r == 0;
        CHECK(zero);
        // a setting out of range is stored as Auto; an unknown device value as the keyboard
        f.glyph_setting = 17;
        f.device = 5;
        f.detected = KILN_UI_PAD_GLYPHS_AUTO;
        fill(f, &in);
        CHECK(in.glyph_setting == KILN_UI_PAD_GLYPHS_AUTO && in.glyphs == KILN_UI_PAD_GLYPHS_XBOX);
        CHECK(in.device == KILN_UI_DEVICE_KEYBOARD);
        // the defaults before the first frame: keyboard, Xbox, nothing held, not live
        fill(Facts{}, &in);
        CHECK(in.device == KILN_UI_DEVICE_KEYBOARD && in.glyphs == KILN_UI_PAD_GLYPHS_XBOX && in.flags == 0 &&
              in.pad_held == 0 && in.frame == 0);
    }
    // device_frame: the frame the device last changed
    {
        Latch l;
        CHECK(l.frame(1, KILN_UI_DEVICE_KEYBOARD) == 0);
        CHECK(l.frame(2, KILN_UI_DEVICE_GAMEPAD) == 2);
        CHECK(l.frame(3, KILN_UI_DEVICE_GAMEPAD) == 2);
        CHECK(l.frame(9, KILN_UI_DEVICE_KEYBOARD) == 9);
    }
    // the snapshot's pad is the one ImGui was fed this frame, never a poll that came after the feed (the B press seen by the
    // snapshot a frame before ImGui's B key: the shell, which reads both, stepped back twice)
    {
        FedPad fed;
        const auto same = [](const PadState& a, const PadState& b) { return std::memcmp(&a, &b, sizeof a) == 0; };
        CHECK(same(fed.snapshot(true), pad()));  // nothing fed yet: idle
        CHECK(fed.take(pad()));                  // the first state of a capture is always fed
        CHECK(!fed.take(pad()));                 // unchanged: ImGui has it
        CHECK(fed.take(pad(kB)));                // B: fed
        CHECK(fed.snapshot(true).buttons == kB);
        // frame N fed an idle pad; a poll with B held lands before the snapshot (input.cpp latches fed.snapshot(), never
        // the polls again): the snapshot says what ImGui has
        CHECK(fed.take(pad()));
        CHECK(fed.snapshot(true).buttons == 0);
        CHECK(pad_held(fed.snapshot(true)) == 0);
        // frame N+1 feeds the B: ImGui's key and the snapshot's B together, once
        CHECK(fed.take(pad(kB)));
        CHECK(pad_held(fed.snapshot(true)) == KILN_UI_PAD_B);
        CHECK(same(fed.snapshot(false), pad()));  // not feeding (Kiln does not have the input): idle
        fed.reset();                              // the capture ended
        CHECK(same(fed.snapshot(true), pad()));
        CHECK(fed.take(pad(kB)));  // the next capture feeds afresh, even the same state
    }

    if (failures) {
        std::fprintf(stderr, "input_device_test: %d of %d checks failed\n", failures, checks);
        return EXIT_FAILURE;
    }
    std::printf("input_device_test: ok (%d checks)\n", checks);
    return EXIT_SUCCESS;
}
