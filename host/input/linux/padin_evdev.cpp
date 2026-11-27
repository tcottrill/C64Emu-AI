// padin.h on Linux: gamepads through the copied evdev files (evdev_joystick.cpp: hotplug
// rescan, rumble). From the gamepad half of the author's UltraHLE linux/pad_evdev.cpp.
//
// The evdev layer is not thread safe: a lock keeps read, rumble, name and shutdown apart.
// Nothing outside this file runs while the lock is held.

#include "../padin.h"
#include "../padin_scale.h"
#include "joystick.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

// Added to evdev_joystick.cpp (see host/REUSE.md): one pad's state without the D-pad
// override that joy[] applies to the left stick. Sticks -128..127 with up negative,
// triggers 0..255, buttons AAE_JOYBTN_*. False when the slot has no pad.
bool evdev_pad_raw(int slot, uint16_t* buttons, int* lx, int* ly, int* rx, int* ry, int* lt, int* rt);

// AAE_JOYBTN_* and padin's bits are both XInput's.
static_assert(AAE_JOYBTN_A == padin::A && AAE_JOYBTN_B == padin::B && AAE_JOYBTN_X == padin::X &&
              AAE_JOYBTN_Y == padin::Y && AAE_JOYBTN_START == padin::START && AAE_JOYBTN_BACK == padin::BACK &&
              AAE_JOYBTN_LEFT_THUMB == padin::LTHUMB && AAE_JOYBTN_RIGHT_THUMB == padin::RTHUMB &&
              AAE_JOYBTN_DPAD_UP == padin::DPAD_UP && AAE_JOYBTN_DPAD_DOWN == padin::DPAD_DOWN &&
              AAE_JOYBTN_DPAD_LEFT == padin::DPAD_LEFT && AAE_JOYBTN_DPAD_RIGHT == padin::DPAD_RIGHT &&
              AAE_JOYBTN_LEFT_SHOULDER == padin::LSHOULDER && AAE_JOYBTN_RIGHT_SHOULDER == padin::RSHOULDER,
              "AAE_JOYBTN_* and padin's bits are both XInput's");
static_assert(padin::slots <= MAX_JOYSTICKS, "every padin slot is an evdev slot");

namespace {

std::mutex lock;
std::atomic<bool> changed{false};
std::string names[padin::slots];

bool valid(int slot) { return slot >= 0 && slot < padin::slots; }

// Read events and rescan for new pads now and then (lock held).
void poll_pads() {
    if (!_joystick_installed) install_joystick();
    if (changed.exchange(false)) joystick_device_change();
    poll_joystick();
}

} // namespace

namespace padin {

void device_change() {
    changed = true;
}

bool read(int slot, State* state) {
    if (!state) return false;
    std::memset(state, 0, sizeof(*state));
    if (!valid(slot)) return false;

    uint16_t buttons;
    int lx, ly, rx, ry, lt, rt;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (slot == 0) poll_pads(); // once per frame
        if (!evdev_pad_raw(slot, &buttons, &lx, &ly, &rx, &ry, &lt, &rt)) return false;
    }
    state->buttons = buttons;
    state->lx = stick_from_evdev(lx);
    state->ly = stick_from_evdev(ly, true);
    state->rx = stick_from_evdev(rx);
    state->ry = stick_from_evdev(ry, true);
    state->lt = (uint8_t)(lt < 0 ? 0 : lt > 255 ? 255 : lt);
    state->rt = (uint8_t)(rt < 0 ? 0 : rt > 255 ? 255 : rt);
    return true;
}

void rumble(int slot, int heavy, int light) {
    if (!valid(slot)) return;
    if (heavy < 0) heavy = 0;
    if (heavy > 65535) heavy = 65535;
    if (light < 0) light = 0;
    if (light > 65535) light = 65535;
    std::lock_guard<std::mutex> guard(lock);
    joystick_set_rumble(slot, heavy / 65535.0f, light / 65535.0f);
}

const char* name(int slot) {
    if (!valid(slot)) return "";
    std::lock_guard<std::mutex> guard(lock);
    uint16_t buttons;
    int lx, ly, rx, ry, lt, rt;
    if (!evdev_pad_raw(slot, &buttons, &lx, &ly, &rx, &ry, &lt, &rt)) {
        names[slot].clear();
    } else {
        names[slot] = joystick_get_display_name(slot);
    }
    return names[slot].c_str();
}

void shutdown() {
    std::lock_guard<std::mutex> guard(lock);
    if (_joystick_installed) remove_joystick();
}

} // namespace padin
