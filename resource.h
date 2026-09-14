// =============================================================================
// resource.h - Resource IDs for Commodore 64 Emulator
// =============================================================================

#pragma once

#ifndef IDC_STATIC
#define IDC_STATIC                      -1
#endif

// Application identifiers
#define IDC_WINDOWCODE                  101
#define IDS_APP_TITLE                   102
#define IDI_WINDOWCODE                  103
#define IDI_SMALL                       104

// Dialog identifiers
#define IDD_ABOUTBOX                    110
#define IDD_JOYSTICK_KEYS               111

// Menu identifiers
#define IDM_LOADROM                     40001
#define IDM_LOADPRG                     40002
#define IDM_RESET                       40003
#define IDM_EXIT                        40004
#define IDM_ABOUT                       40005
#define IDM_VIDEO_NTSC                  40006
#define IDM_VIDEO_PAL                   40007
#define IDM_SCALE_1X                    40008
#define IDM_SCALE_2X                    40009
#define IDM_SCALE_3X                    40010
#define IDM_SCALE_4X                    40011
#define IDM_LOADDISK                    40012
#define IDM_EJECTCART                   40013

// Joystick menu identifiers
#define IDM_JOY_PORT1                   40020
#define IDM_JOY_PORT2                   40021
#define IDM_JOY_KEYS_ARROWS             40022
#define IDM_JOY_KEYS_WASD               40023
#define IDM_JOY_KEYS_NUMPAD             40024
#define IDM_JOY_KEYS_CUSTOM             40025

//Fullscreen Toggle
#define IDM_TOGGLE_FULLSCREEN           40026

// Drive mode (low-level emulation vs high-level KERNAL trap)
#define IDM_DRIVE_LLE                   40030
#define IDM_DRIVE_HLE                   40031

// Joystick key dialog controls
#define IDC_JOY_UP                      1001
#define IDC_JOY_DOWN                    1002
#define IDC_JOY_LEFT                    1003
#define IDC_JOY_RIGHT                   1004
#define IDC_JOY_FIRE                    1005
#define IDC_JOY_CAPTURE                 1006

// Accelerator table
#define IDC_ACCELERATOR                 120

// String table
#define IDS_APP_TITLE_LONG              200

// Next default values for new objects
#ifdef APSTUDIO_INVOKED
#ifndef APSTUDIO_READONLY_SYMBOLS
#define _APS_NEXT_RESOURCE_VALUE        112
#define _APS_NEXT_COMMAND_VALUE         40030
#define _APS_NEXT_CONTROL_VALUE         1010
#define _APS_NEXT_SYMED_VALUE           101
#endif
#endif
