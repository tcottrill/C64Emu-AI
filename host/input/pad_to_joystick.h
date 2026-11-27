// pad_to_joystick.h - what a game controller's state means for a C64 joystick.
// No platform code and no emulator includes, so it is tested on its own.

#pragma once

#include "padin.h"

struct JoyBits {
    bool up, down, left, right, fire;
};

// The D-pad and the left stick both steer (either sets a direction; the stick has to be
// beyond `deadzone`, and up positive on the stick is C64 up). Fire is A, B, X or Y, or
// either trigger past half.
JoyBits pad_to_joystick(const padin::State& state, int deadzone = 12000);
