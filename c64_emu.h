#pragma once
#ifndef C64_APP_H
#define C64_APP_H

#ifdef C64_WX
#include "host/keys.h"
#else
#include <windows.h>
#endif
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
// Note: We still pass HWND for the File Open Dialog helper, 
// but the core logic resides here.
#ifndef C64_WX
void App_LoadRomDialog(HWND hWnd);
void App_LoadPRGDialog(HWND hWnd);
void App_LoadDiskDialog(HWND hWnd);
#endif
bool App_LoadRom(const std::string& path);
bool App_LoadPRG(const std::string& path);
bool App_BasicReady();
bool App_KeyboardReleased();
bool App_LoadDisk(const std::string& path);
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
