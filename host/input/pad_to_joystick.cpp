#include "pad_to_joystick.h"

JoyBits pad_to_joystick(const padin::State& state, int deadzone) {
    // int, so -32768 can be negated and compared without wrapping.
    const int lx = state.lx;
    const int ly = state.ly;
    const uint16_t b = state.buttons;

    JoyBits j{};
    j.up = (b & padin::DPAD_UP) != 0 || ly > deadzone;
    j.down = (b & padin::DPAD_DOWN) != 0 || ly < -deadzone;
    j.left = (b & padin::DPAD_LEFT) != 0 || lx < -deadzone;
    j.right = (b & padin::DPAD_RIGHT) != 0 || lx > deadzone;
    j.fire = (b & (padin::A | padin::B | padin::X | padin::Y)) != 0 || state.lt > 127 || state.rt > 127;
    return j;
}
