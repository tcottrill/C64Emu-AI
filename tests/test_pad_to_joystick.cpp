// pad_to_joystick: what a game controller's state means for a C64 joystick, and the
// evdev-to-padin stick scaling. Plain code, no pad and no display needed.
#include "microtest.h"
#include "host/input/pad_to_joystick.h"
#include "host/input/padin_scale.h"

static padin::State neutral() {
    padin::State s{};
    return s;
}

static bool none(const JoyBits& j) { return !j.up && !j.down && !j.left && !j.right && !j.fire; }

// Exactly the given directions, no fire.
static bool dirs(const JoyBits& j, bool up, bool down, bool left, bool right) {
    return j.up == up && j.down == down && j.left == left && j.right == right && !j.fire;
}

static void run_all() {
    const int dz = 12000;

    // ---- neutral ----
    CHECK(none(pad_to_joystick(neutral())));

    // ---- each D-pad bit ----
    { padin::State s = neutral(); s.buttons = padin::DPAD_UP;    CHECK(dirs(pad_to_joystick(s), true, false, false, false)); }
    { padin::State s = neutral(); s.buttons = padin::DPAD_DOWN;  CHECK(dirs(pad_to_joystick(s), false, true, false, false)); }
    { padin::State s = neutral(); s.buttons = padin::DPAD_LEFT;  CHECK(dirs(pad_to_joystick(s), false, false, true, false)); }
    { padin::State s = neutral(); s.buttons = padin::DPAD_RIGHT; CHECK(dirs(pad_to_joystick(s), false, false, false, true)); }
    { padin::State s = neutral(); s.buttons = padin::DPAD_UP | padin::DPAD_RIGHT; CHECK(dirs(pad_to_joystick(s), true, false, false, true)); }

    // ---- the stick at the edge of the dead zone, each axis and direction (default dead zone) ----
    { padin::State s = neutral(); s.lx = (int16_t)dz;        CHECK(none(pad_to_joystick(s))); }          // on the edge: inside
    { padin::State s = neutral(); s.lx = (int16_t)(dz + 1);  CHECK(dirs(pad_to_joystick(s), false, false, false, true)); }
    { padin::State s = neutral(); s.lx = (int16_t)-dz;       CHECK(none(pad_to_joystick(s))); }
    { padin::State s = neutral(); s.lx = (int16_t)(-dz - 1); CHECK(dirs(pad_to_joystick(s), false, false, true, false)); }
    { padin::State s = neutral(); s.ly = (int16_t)dz;        CHECK(none(pad_to_joystick(s))); }
    { padin::State s = neutral(); s.ly = (int16_t)(dz + 1);  CHECK(dirs(pad_to_joystick(s), true, false, false, false)); }   // up positive = C64 up
    { padin::State s = neutral(); s.ly = (int16_t)-dz;       CHECK(none(pad_to_joystick(s))); }
    { padin::State s = neutral(); s.ly = (int16_t)(-dz - 1); CHECK(dirs(pad_to_joystick(s), false, true, false, false)); }
    // the right stick steers nothing
    { padin::State s = neutral(); s.rx = 32767; s.ry = 32767; CHECK(none(pad_to_joystick(s))); }
    // a different dead zone
    { padin::State s = neutral(); s.lx = 5000; CHECK(none(pad_to_joystick(s))); CHECK(pad_to_joystick(s, 4000).right); CHECK(!pad_to_joystick(s, 5000).right); }

    // ---- the stick and the D-pad together ----
    { padin::State s = neutral(); s.buttons = padin::DPAD_LEFT; s.ly = 30000; CHECK(dirs(pad_to_joystick(s), true, false, true, false)); }
    { padin::State s = neutral(); s.buttons = padin::DPAD_UP; s.ly = -30000;   // opposite: both are set, as on a real stick that is held both ways
        JoyBits j = pad_to_joystick(s); CHECK(j.up && j.down); }
    { padin::State s = neutral(); s.buttons = padin::DPAD_RIGHT; s.lx = 30000; CHECK(dirs(pad_to_joystick(s), false, false, false, true)); }

    // ---- fire ----
    const uint16_t faces[] = {padin::A, padin::B, padin::X, padin::Y};
    for (uint16_t b : faces) {
        padin::State s = neutral(); s.buttons = b;
        JoyBits j = pad_to_joystick(s);
        CHECK(j.fire && !j.up && !j.down && !j.left && !j.right);
    }
    // other buttons do not fire
    const uint16_t others[] = {padin::START, padin::BACK, padin::LTHUMB, padin::RTHUMB, padin::LSHOULDER, padin::RSHOULDER};
    for (uint16_t b : others) {
        padin::State s = neutral(); s.buttons = b;
        CHECK(none(pad_to_joystick(s)));
    }
    // triggers: 127 is not past half, 128 is
    { padin::State s = neutral(); s.lt = 127; CHECK(none(pad_to_joystick(s))); }
    { padin::State s = neutral(); s.lt = 128; CHECK(pad_to_joystick(s).fire); }
    { padin::State s = neutral(); s.rt = 127; CHECK(none(pad_to_joystick(s))); }
    { padin::State s = neutral(); s.rt = 128; CHECK(pad_to_joystick(s).fire); }
    { padin::State s = neutral(); s.lt = 255; s.rt = 255; CHECK(pad_to_joystick(s).fire); }
    // fire together with a direction
    { padin::State s = neutral(); s.buttons = padin::A | padin::DPAD_DOWN; JoyBits j = pad_to_joystick(s); CHECK(j.fire && j.down && !j.up); }

    // ---- extremes ----
    { padin::State s = neutral(); s.lx = -32768; s.ly = -32768; JoyBits j = pad_to_joystick(s); CHECK(j.left && j.down && !j.right && !j.up && !j.fire); }
    { padin::State s = neutral(); s.lx = 32767;  s.ly = 32767;  JoyBits j = pad_to_joystick(s); CHECK(j.right && j.up && !j.left && !j.down && !j.fire); }
    { padin::State s = neutral(); s.buttons = 0xFFFF; s.lt = 255; s.rt = 255; s.lx = -32768; s.ly = 32767;
        JoyBits j = pad_to_joystick(s); CHECK(j.up && j.down && j.left && j.right && j.fire); }
    CHECK(none(pad_to_joystick(neutral(), 32767)));
    { padin::State s = neutral(); s.lx = 32767; CHECK(none(pad_to_joystick(s, 32767))); }    // nothing is beyond the largest dead zone ...
    { padin::State s = neutral(); s.lx = -32768; CHECK(dirs(pad_to_joystick(s, 32767), false, false, true, false)); }  // ... except -32768 (one further out)

    // ---- evdev stick scaling (-128..127, up negative) to padin's (-32768..32767, up positive) ----
    CHECK_EQ(padin::stick_from_evdev(-128), -32768);      // not wrapped to a positive value
    CHECK_EQ(padin::stick_from_evdev(127), 32767);
    CHECK_EQ(padin::stick_from_evdev(0), 0);
    CHECK_EQ(padin::stick_from_evdev(-1), -256);
    CHECK_EQ(padin::stick_from_evdev(1), 258);
    CHECK_EQ(padin::stick_from_evdev(-500), -32768);      // out of range clamps
    CHECK_EQ(padin::stick_from_evdev(500), 32767);
    // Y: the sign flips; the most negative input (stick up) is the most positive output
    CHECK_EQ(padin::stick_from_evdev(-128, true), 32767);
    CHECK_EQ(padin::stick_from_evdev(-64, true), padin::stick_from_evdev(64));
    CHECK_EQ(padin::stick_from_evdev(0, true), 0);
    CHECK_EQ(padin::stick_from_evdev(127, true), -32512);
    CHECK_EQ(padin::stick_from_evdev(500, true), -32768);
    // every input keeps its direction: negative in, negative out, and monotonic
    {
        bool ok = true;
        int previous = -40000;
        for (int v = -128; v <= 127; ++v) {
            int o = padin::stick_from_evdev(v);
            if ((v < 0) != (o < 0) && v != 0) ok = false;
            if (o < previous) ok = false;
            previous = o;
        }
        CHECK(ok);
    }
    // evdev up (negative) through the scaling and the mapping is C64 up
    { padin::State s = neutral(); s.ly = padin::stick_from_evdev(-128, true); CHECK(pad_to_joystick(s).up); }
    { padin::State s = neutral(); s.ly = padin::stick_from_evdev(127, true);  CHECK(pad_to_joystick(s).down); }
}

TEST_MAIN()
