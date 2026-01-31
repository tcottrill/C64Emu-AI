//------------------------------------------------------------------------------
// joystick.h
// Unified joystick support with Allegro-compatible API
// Supports XInput (preferred) and Win32 WinMM fallback
//------------------------------------------------------------------------------
#pragma once

#ifndef JOYSTICK_H
#define JOYSTICK_H

//------------------------------------------------------------------------------
// Configuration Constants
//------------------------------------------------------------------------------

#define MAX_JOYSTICKS           8
#define MAX_JOYSTICK_AXIS       3
#define MAX_JOYSTICK_STICKS     5
#define MAX_JOYSTICK_BUTTONS    32

//------------------------------------------------------------------------------
// Joystick Status Flags
//------------------------------------------------------------------------------

#define JOYFLAG_DIGITAL             1
#define JOYFLAG_ANALOGUE            2
#define JOYFLAG_CALIB_DIGITAL       4
#define JOYFLAG_CALIB_ANALOGUE      8
#define JOYFLAG_CALIBRATE           16
#define JOYFLAG_SIGNED              32
#define JOYFLAG_UNSIGNED            64

// Alternative spellings
#define JOYFLAG_ANALOG              JOYFLAG_ANALOGUE
#define JOYFLAG_CALIB_ANALOG        JOYFLAG_CALIB_ANALOGUE

//------------------------------------------------------------------------------
// Joystick Data Structures
//------------------------------------------------------------------------------

// Information about a single joystick axis
typedef struct JOYSTICK_AXIS_INFO {
    int pos;            // Position: -128..127 (signed) or 0..255 (unsigned)
    int d1;             // Digital flag: negative direction
    int d2;             // Digital flag: positive direction
    const char* name;
} JOYSTICK_AXIS_INFO;

// Information about one or more axes (a stick or slider)
typedef struct JOYSTICK_STICK_INFO {
    int flags;
    int num_axis;
    JOYSTICK_AXIS_INFO axis[MAX_JOYSTICK_AXIS];
    const char* name;
} JOYSTICK_STICK_INFO;

// Information about a joystick button
typedef struct JOYSTICK_BUTTON_INFO {
    int b;              // Button state: 0 or 1
    const char* name;
} JOYSTICK_BUTTON_INFO;

// Information about an entire joystick
typedef struct JOYSTICK_INFO {
    int flags;
    int num_sticks;
    int num_buttons;
    JOYSTICK_STICK_INFO stick[MAX_JOYSTICK_STICKS];
    JOYSTICK_BUTTON_INFO button[MAX_JOYSTICK_BUTTONS];
} JOYSTICK_INFO;

//------------------------------------------------------------------------------
// Global Joystick State (Allegro-compatible)
//------------------------------------------------------------------------------

extern int num_joysticks;
extern int _joystick_installed;
extern JOYSTICK_INFO joy[MAX_JOYSTICKS];

//------------------------------------------------------------------------------
// Allegro-Style Convenience Macros
//------------------------------------------------------------------------------

// Joystick 1
#define joy_x           (joy[0].stick[0].axis[0].pos)
#define joy_y           (joy[0].stick[0].axis[1].pos)
#define joy_left        (joy[0].stick[0].axis[0].d1)
#define joy_right       (joy[0].stick[0].axis[0].d2)
#define joy_up          (joy[0].stick[0].axis[1].d1)
#define joy_down        (joy[0].stick[0].axis[1].d2)
#define joy_b1          (joy[0].button[0].b)
#define joy_b2          (joy[0].button[1].b)
#define joy_b3          (joy[0].button[2].b)
#define joy_b4          (joy[0].button[3].b)
#define joy_b5          (joy[0].button[4].b)
#define joy_b6          (joy[0].button[5].b)
#define joy_b7          (joy[0].button[6].b)
#define joy_b8          (joy[0].button[7].b)
#define joy_throttle    (joy[0].stick[2].axis[0].pos)

// Joystick 2
#define joy2_x          (joy[1].stick[0].axis[0].pos)
#define joy2_y          (joy[1].stick[0].axis[1].pos)
#define joy2_left       (joy[1].stick[0].axis[0].d1)
#define joy2_right      (joy[1].stick[0].axis[0].d2)
#define joy2_up         (joy[1].stick[0].axis[1].d1)
#define joy2_down       (joy[1].stick[0].axis[1].d2)
#define joy2_b1         (joy[1].button[0].b)
#define joy2_b2         (joy[1].button[1].b)
#define joy2_b3         (joy[1].button[2].b)
#define joy2_b4         (joy[1].button[3].b)
#define joy2_b5         (joy[1].button[4].b)
#define joy2_b6         (joy[1].button[5].b)
#define joy2_b7         (joy[1].button[6].b)
#define joy2_b8         (joy[1].button[7].b)
#define joy2_throttle   (joy[1].stick[2].axis[0].pos)

// Hat (derived from stick[1] for WinMM compatibility)
#define joy_hat         ((joy[0].stick[1].axis[0].d1) ? 1 :             \
                           ((joy[0].stick[1].axis[0].d2) ? 3 :          \
                              ((joy[0].stick[1].axis[1].d1) ? 4 :       \
                                 ((joy[0].stick[1].axis[1].d2) ? 2 :    \
                                    0))))

// Hat for Joystick2
#define joy2_hat         ((joy[1].stick[1].axis[0].d1) ? 1 :             \
                           ((joy[1].stick[1].axis[0].d2) ? 3 :          \
                              ((joy[1].stick[1].axis[1].d1) ? 4 :       \
                                 ((joy[1].stick[1].axis[1].d2) ? 2 :    \
                                    0))))


#define JOY_HAT_CENTRE  0
#define JOY_HAT_CENTER  0
#define JOY_HAT_LEFT    1
#define JOY_HAT_DOWN    2
#define JOY_HAT_RIGHT   3
#define JOY_HAT_UP      4

//------------------------------------------------------------------------------
// Public API
//------------------------------------------------------------------------------

// Initialize joystick support. Returns 0 on success, -1 on failure.
// NOTE: Returns success even if no joysticks are currently connected,
// allowing hotplug detection during polling.
int install_joystick();

// Shut down joystick support.
void remove_joystick();

// Poll current joystick state. Returns 0 on success, -1 on failure.
// Automatically handles hotplug detection for XInput controllers.
int poll_joystick();

//------------------------------------------------------------------------------
// Hotplug Callback Support
//------------------------------------------------------------------------------

// Callback signature: index is the XInput slot (0-3) or joy[] index,
// connected indicates plug/unplug, message may contain error info.
typedef void (*JoystickHotplugCallback)(int index, bool connected, const char* message);

void set_joystick_hotplug_callback(JoystickHotplugCallback callback);

//------------------------------------------------------------------------------
// Query Functions
//------------------------------------------------------------------------------

// Returns true if currently using XInput driver
bool joystick_using_xinput();

// Returns the name of the active driver ("XInput", "WinMM", or "None")
const char* joystick_driver_name();

// Returns true if any joystick is currently connected
bool joystick_any_connected();

#endif // JOYSTICK_H
