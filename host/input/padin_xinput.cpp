// padin.h on Windows: XInput. From the author's UltraHLE pad_win32.c.
//
// Polling an empty slot is slow, so an empty slot is retried only every retry_reads
// reads, or at once after a device change (WM_DEVICECHANGE, padin::device_change).

#include "padin.h"

#include <windows.h>
#include <xinput.h>

#include <atomic>
#include <cstring>

#ifdef _MSC_VER
#pragma comment(lib, "xinput.lib")
#endif

static_assert(padin::DPAD_UP == XINPUT_GAMEPAD_DPAD_UP && padin::DPAD_DOWN == XINPUT_GAMEPAD_DPAD_DOWN &&
              padin::DPAD_LEFT == XINPUT_GAMEPAD_DPAD_LEFT && padin::DPAD_RIGHT == XINPUT_GAMEPAD_DPAD_RIGHT,
              "padin D-pad bits are XInput's");
static_assert(padin::START == XINPUT_GAMEPAD_START && padin::BACK == XINPUT_GAMEPAD_BACK &&
              padin::LTHUMB == XINPUT_GAMEPAD_LEFT_THUMB && padin::RTHUMB == XINPUT_GAMEPAD_RIGHT_THUMB,
              "padin start, back and thumb bits are XInput's");
static_assert(padin::LSHOULDER == XINPUT_GAMEPAD_LEFT_SHOULDER && padin::RSHOULDER == XINPUT_GAMEPAD_RIGHT_SHOULDER,
              "padin shoulder bits are XInput's");
static_assert(padin::A == XINPUT_GAMEPAD_A && padin::B == XINPUT_GAMEPAD_B &&
              padin::X == XINPUT_GAMEPAD_X && padin::Y == XINPUT_GAMEPAD_Y,
              "padin face button bits are XInput's");
static_assert(padin::slots == XUSER_MAX_COUNT, "padin has XInput's number of slots");

namespace {

constexpr int retry_reads = 60;

std::atomic<bool> connected[padin::slots];   // rumble may be called from another thread
int retry[padin::slots];                     // reads left before an empty slot is asked again
std::atomic<unsigned> generation{0};         // counts device changes
unsigned seen[padin::slots];                 // the generation each slot last reacted to

bool valid(int slot) { return slot >= 0 && slot < padin::slots; }

} // namespace

namespace padin {

void device_change() {
    generation.fetch_add(1);
}

bool read(int slot, State* state) {
    if (!state) return false;
    std::memset(state, 0, sizeof(*state));
    if (!valid(slot)) return false;

    // A device change ends the wait for every empty slot, whichever order the slots are read in.
    const unsigned now = generation.load();
    if (seen[slot] != now) {
        seen[slot] = now;
        retry[slot] = 0;
    }
    if (!connected[slot] && retry[slot] > 0) {
        --retry[slot];
        return false;
    }
    XINPUT_STATE x;
    std::memset(&x, 0, sizeof(x));
    if (XInputGetState((DWORD)slot, &x) != ERROR_SUCCESS) {
        connected[slot] = false;
        retry[slot] = retry_reads;
        return false;
    }
    connected[slot] = true;
    state->buttons = x.Gamepad.wButtons;
    state->lx = x.Gamepad.sThumbLX;
    state->ly = x.Gamepad.sThumbLY;
    state->rx = x.Gamepad.sThumbRX;
    state->ry = x.Gamepad.sThumbRY;
    state->lt = x.Gamepad.bLeftTrigger;
    state->rt = x.Gamepad.bRightTrigger;
    return true;
}

void rumble(int slot, int heavy, int light) {
    // An XInput call on an empty slot is slow: only for a pad read() found connected.
    if (!valid(slot) || !connected[slot]) return;
    if (heavy < 0) heavy = 0;
    if (heavy > 65535) heavy = 65535;
    if (light < 0) light = 0;
    if (light > 65535) light = 65535;
    XINPUT_VIBRATION v;
    v.wLeftMotorSpeed = (WORD)heavy;
    v.wRightMotorSpeed = (WORD)light;
    XInputSetState((DWORD)slot, &v);
}

const char* name(int slot) {
    static const char* const names[slots] = {"Xbox controller 1", "Xbox controller 2",
                                             "Xbox controller 3", "Xbox controller 4"};
    return (valid(slot) && connected[slot]) ? names[slot] : "";
}

void shutdown() {
    for (int slot = 0; slot < slots; ++slot) {
        rumble(slot, 0, 0);
        connected[slot] = false;
        retry[slot] = 0;
    }
}

} // namespace padin
