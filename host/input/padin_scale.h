// padin_scale.h - from the evdev layer's stick range to padin's, as a pure function.
//
// The evdev layer reports a stick as -128..127 with up negative. padin wants
// -32768..32767 with up positive. UltraHLE multiplied by 258 into an int16_t, which wraps
// at -128 (-128*258 = -33024 -> a large positive number). This clamps and maps -128 to
// -32768 and 127 to 32767 exactly.

#pragma once

#include <cstdint>

namespace padin {

// flip: negate first (the Y axis: evdev up is negative, padin up is positive).
inline int16_t stick_from_evdev(int v, bool flip = false) {
    if (flip) v = -v;
    if (v < -128) v = -128;
    if (v > 127) v = 127;
    return (int16_t)(v < 0 ? v * 256 : (v * 32767 + 63) / 127);
}

} // namespace padin
