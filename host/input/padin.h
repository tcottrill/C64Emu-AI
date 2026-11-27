// padin.h - game controllers: up to four pads in the Xbox layout, one state per pad.
//
// The design comes from the author's UltraHLE project (src/padin.h, pad_win32.c and
// linux/pad_evdev.cpp). Brought over here as C++ in a namespace, with:
//   left out: padin_key (wxWidgets handles keys here) and padin_joy (the WinMM joystick),
//             and on Linux the controller shortcuts UltraHLE runs under its lock;
//   fixed:    read and rumble reject a slot outside 0..slots-1; rumble no longer calls
//             XInput for a slot that is not known to be connected; the device-change
//             flag is atomic on both platforms; the Linux stick scaling cannot wrap at
//             -128 (padin_scale.h, tested); no code outside this module runs while the
//             Linux lock is held.
//
// padin_xinput.cpp reads Windows (XInput); linux/padin_evdev.cpp reads evdev through the
// copied evdev files. Neither adds a dependency on the emulator.

#pragma once

#include <cstdint>

namespace padin {

constexpr int slots = 4;

// Button bits: XInput's own values (padin_xinput.cpp checks they agree).
constexpr uint16_t DPAD_UP    = 0x0001;
constexpr uint16_t DPAD_DOWN  = 0x0002;
constexpr uint16_t DPAD_LEFT  = 0x0004;
constexpr uint16_t DPAD_RIGHT = 0x0008;
constexpr uint16_t START      = 0x0010;
constexpr uint16_t BACK       = 0x0020;
constexpr uint16_t LTHUMB     = 0x0040;
constexpr uint16_t RTHUMB     = 0x0080;
constexpr uint16_t LSHOULDER  = 0x0100;
constexpr uint16_t RSHOULDER  = 0x0200;
constexpr uint16_t A          = 0x1000;
constexpr uint16_t B          = 0x2000;
constexpr uint16_t X          = 0x4000;
constexpr uint16_t Y          = 0x8000;

struct State {
    uint16_t buttons;   // the bits above
    int16_t  lx, ly;    // left stick, -32768..32767, up is positive
    int16_t  rx, ry;    // right stick, the same
    uint8_t  lt, rt;    // triggers 0..255
};

// True, and the state, when a pad is connected in that slot (*state is zeroed
// otherwise). Call once per frame for each slot, slot 0 first: a backend polls its
// hardware on slot 0 and may skip empty slots for a while (XInput's are slow); a
// device change ends that wait. A slot outside 0..slots-1 reads as not connected.
bool read(int slot, State* state);

// Rumble motors 0..65535 (heavy = low frequency, light = high frequency). Does nothing
// for a slot that is out of range or not connected.
void rumble(int slot, int heavy, int light);

// The windowing code calls this when the system reports a device change
// (WM_DEVICECHANGE on Windows). Safe from any thread.
void device_change();

// A name to show for the pad in a slot; "" when none is connected there. The pointer
// stays valid until the next call of name() for the same slot.
const char* name(int slot);

// Stops rumble and releases the hardware.
void shutdown();

} // namespace padin
