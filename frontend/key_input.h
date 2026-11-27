// Keyboard input for the wxWidgets frontend: translating a wxKeyEvent into the
// program's key number. The numbers are Windows virtual-key codes; they are what the
// settings (joystick keys, keyboard bindings) save, so they must never change.
#pragma once
#include <wx/event.h>

namespace frontend {

// Key numbers the code needs that host/keys.h does not name.
inline constexpr int KEY_PAUSE = 19;
inline constexpr int KEY_CAPSLOCK = 20;
inline constexpr int KEY_PRINTSCREEN = 44;
inline constexpr int KEY_LWIN = 91;
inline constexpr int KEY_RWIN = 92;
inline constexpr int KEY_APPS = 93;
inline constexpr int KEY_NUMPAD_DECIMAL = 110;
inline constexpr int KEY_NUMLOCK = 144;
inline constexpr int KEY_SCROLLLOCK = 145;

// The program's key number for a key event, or 0 when the key has none.
int key_id(const wxKeyEvent& event);

}
