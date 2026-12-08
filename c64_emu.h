#pragma once
#ifndef C64_APP_H
#define C64_APP_H

#include "host/keys.h"
#include <cstdint>
#include "commodore64.h" 

// =============================================================
// SHARED CONSTANTS
// =============================================================
#define C64_SCREEN_WIDTH  384
#define C64_SCREEN_HEIGHT 262

// Pixel aspect ratios
static const float PAR_PAL = 0.9375f;
static const float PAR_NTSC = 0.75f;

// =============================================================
// JOYSTICK CONFIGURATION
// =============================================================

// Key scheme presets
enum JoystickKeyScheme {
    JOY_SCHEME_ARROWS,      // Arrow keys + Right Ctrl
    JOY_SCHEME_WASD,        // WASD + Space
    JOY_SCHEME_NUMPAD,      // Numpad 8/2/4/6 + 0
    JOY_SCHEME_CUSTOM       // User-defined keys
};

// Joystick key mapping structure
struct JoystickKeyConfig {
    int key_up;
    int key_down;
    int key_left;
    int key_right;
    int key_fire;
};

// =============================================================
// APP INTERFACE
// =============================================================

// Lifecycle
bool App_Init();
void App_Shutdown();
void App_Update(); // Runs emulation frame + audio update

// Warp / fast-forward (speeds up the slow standard 1541 loads)
void App_ToggleWarp();          // manual warp on/off (F11)
bool App_WarpActive();          // currently warping?
void App_SetWarpOnDisk(bool on);// auto-warp while the drive loads (default on)
bool App_GetWarpOnDisk();

// Drive mode: low-level 1541 emulation vs high-level KERNAL trap (HLE)
void App_SetDriveMode(bool lle);   // switch drive + re-mount current disk + persist
bool App_IsDriveLLE();             // is the low-level drive active?
bool App_DriveLLEAvailable();      // is the dos1541 ROM loaded (LLE possible)?
bool App_TakeDriveLed();           // was the active drive's light on at any time since the last call?
int  App_DriveTrack();             // the head's track (low-level drive); 0 when unknown or high-level

// Input
void App_KeyCallback(int vk_key, int scancode, int action, int mods);

// Keyboard layout and per-key overrides (see c64_keymap.h). Call on the emulation
// thread. Changing either releases all held keys and is saved in the ini
// ([Keyboard] Mode and Bindings).
void App_SetKeyboardMode(int mode);                       // c64keymap::KeyboardMode: 0 Symbolic, 1 Positional
int  App_GetKeyboardMode();
void App_SetKeyBindings(const std::string& serialized);   // c64keymap::serialize_bindings text
std::string App_GetKeyBindings();

// Video / Region Settings
void App_SetVideoStandard(bool pal);
bool App_IsPAL();
int  App_GetFPS();

// Display Access
// Returns pointer to C64 video buffer (uint32_t ARGB)
const uint32_t* App_GetDisplayBuffer();
bool App_IsRomLoaded();

// File Loading (Wrappers that handle the internal C64 logic)
// The UI passes the filename/path, the App handles the loading.
bool App_LoadRom(const std::string& path);
bool App_LoadPRG(const std::string& path);
bool App_BasicReady();
bool App_KeyboardReleased();
bool App_LoadDisk(const std::string& path);
// Datasette. App_LoadTape attaches a TAP image (rewound, PLAY up); on failure
// error says why and the tape already attached stays.
bool App_LoadTape(const std::string& path, std::string& error);
void App_TapeControl(int command);   // 0 play, 1 stop, 2 rewind, 3 eject
int  App_TapeState();                // bit 0 attached, bit 1 PLAY down, bit 2 at the end, bit 3 motor on
void App_SetWarpOnTape(bool on);     // auto-warp while the tape loads (default on, [Tape] WarpWhilePlaying)
bool App_GetWarpOnTape();
void App_ReleaseInput();
void App_SetRomDirectory(const std::string& path, bool cycle);
uint64_t App_FrameCount();
void App_SetSilent(bool silent);
void App_EjectCartridge();
void App_Reset();

// =============================================================
// JOYSTICK CONFIGURATION API
// =============================================================

// Port selection (1 or 2)
void App_SetJoystickPort(int port);
int  App_GetJoystickPort();

// Key scheme selection
void App_SetJoystickKeyScheme(JoystickKeyScheme scheme);
JoystickKeyScheme App_GetJoystickKeyScheme();

// Custom key configuration
void App_SetJoystickKeys(const JoystickKeyConfig& config);
JoystickKeyConfig App_GetJoystickKeys();

// Helper to get key name string for display
const char* App_GetKeyName(int vk_key);

#endif  // C64_APP_H
