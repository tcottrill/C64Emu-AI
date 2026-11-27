// Translating a wxKeyEvent into the program's key number (Windows virtual-key codes).
#include "key_input.h"
#include "host/keys.h"
#include <wx/defs.h>

namespace frontend {

namespace {

// wxKeyEvent::GetRawKeyFlags() on Windows (the WM_KEYDOWN lParam).
constexpr int msw_scancode_mask = 0x00ff0000;
constexpr int msw_right_shift_scancode = 0x00360000;
constexpr int msw_extended_key = 0x01000000;      // the right-hand Ctrl and Alt

// wxKeyEvent::GetRawKeyCode() on GTK: the X11 keysyms of the right-hand modifiers.
constexpr int keysym_shift_right = 0xffe2;
constexpr int keysym_control_right = 0xffe4;
constexpr int keysym_alt_right = 0xffea;
constexpr int keysym_iso_level3_shift = 0xfe03;   // AltGr

#ifdef __WXGTK__
// Physical key position (Linux evdev scancode) -> the Windows VK that key has
// on a US keyboard. The C64 matrix is positional, so the main typing block is
// mapped by position: a layout-dependent character (AZERTY '&' on the 1 key,
// UK '#') must never be mistaken for a VK with the same number.
int positional_vk(int scancode) {
    static const unsigned char row_digits[] = {
        '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', KEY_MINUS, KEY_EQUALS};
    static const unsigned char row_q[] = {
        'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', KEY_OPENBRACE, KEY_CLOSEBRACE};
    static const unsigned char row_a[] = {
        'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', KEY_SEMICOLON, KEY_QUOTE, KEY_TILDE};
    static const unsigned char row_z[] = {
        KEY_BACKSLASH, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', KEY_COMMA, KEY_STOP, KEY_SLASH};
    if (scancode >= 2 && scancode <= 13) {
        return row_digits[scancode - 2];
    }
    if (scancode >= 16 && scancode <= 27) {
        return row_q[scancode - 16];
    }
    if (scancode >= 30 && scancode <= 41) {
        return row_a[scancode - 30];
    }
    if (scancode >= 43 && scancode <= 53) {
        return row_z[scancode - 43];
    }
    return 0;
}
#endif

// Left or right Shift, Control or Alt: the wx key code does not say which.
int shift_key(const wxKeyEvent& event) {
#ifdef __WXMSW__
    return (event.GetRawKeyFlags() & msw_scancode_mask) == msw_right_shift_scancode ? KEY_RSHIFT : KEY_LSHIFT;
#else
    return event.GetRawKeyCode() == keysym_shift_right ? KEY_RSHIFT : KEY_LSHIFT;
#endif
}

int control_key(const wxKeyEvent& event) {
#ifdef __WXMSW__
    return (event.GetRawKeyFlags() & msw_extended_key) ? KEY_RCONTROL : KEY_LCONTROL;
#else
    return event.GetRawKeyCode() == keysym_control_right ? KEY_RCONTROL : KEY_LCONTROL;
#endif
}

int alt_key(const wxKeyEvent& event) {
#ifdef __WXMSW__
    return (event.GetRawKeyFlags() & msw_extended_key) ? VK_RMENU : VK_LMENU;
#else
    const int raw = event.GetRawKeyCode();
    return raw == keysym_alt_right || raw == keysym_iso_level3_shift ? VK_RMENU : VK_LMENU;
#endif
}

}   // namespace

int key_id(const wxKeyEvent& event) {
    int k = event.GetKeyCode();
#ifdef __WXGTK__
    // GTK reports the X11/Wayland hardware keycode, which is evdev + 8.
    if (int vk = positional_vk(int(event.GetRawKeyFlags()) - 8)) {
        return vk;
    }
#endif
    if (k >= WXK_F1 && k <= WXK_F24) {
        return KEY_F1 + k - WXK_F1;
    }
    if (k >= WXK_NUMPAD0 && k <= WXK_NUMPAD9) {
        return VK_NUMPAD0 + k - WXK_NUMPAD0;
    }
    switch (k) {
    case WXK_SHIFT:
        return shift_key(event);
    case WXK_CONTROL:
        return control_key(event);
    case WXK_ALT:
        return alt_key(event);
    case WXK_NUMPAD_ENTER:
        return KEY_ENTER_PAD;
    default:
        break;
    }
#ifdef __WXMSW__
    // For character keys wx reports the character of the active layout, while
    // Windows also hands us the layout-independent virtual key: use that. It
    // keeps every key binding persisted by the Raw Input frontend valid. Named
    // keys (numpad, navigation, function) keep the portable mapping below so
    // the numpad works the same with NumLock on or off.
    // WXK_NONE is what wx reports for letters of non-Latin layouts.
    const bool character_key = k == WXK_NONE || (k >= 33 && k < 256 && k != WXK_DELETE);
    if (character_key && event.GetRawKeyCode() > 0 && event.GetRawKeyCode() < 256) {
        return int(event.GetRawKeyCode());
    }
#endif
    switch (k) {
    case WXK_RETURN: return KEY_ENTER;
    case WXK_BACK: return VK_BACK;
    case WXK_TAB: return VK_TAB;
    case WXK_ESCAPE: return KEY_ESC;
    case WXK_SPACE: return VK_SPACE;
    case WXK_PAGEUP: return VK_PRIOR;
    case WXK_PAGEDOWN: return VK_NEXT;
    case WXK_END: return VK_END;
    case WXK_HOME: return VK_HOME;
    case WXK_LEFT: return VK_LEFT;
    case WXK_UP: return VK_UP;
    case WXK_RIGHT: return VK_RIGHT;
    case WXK_DOWN: return VK_DOWN;
    case WXK_INSERT: return VK_INSERT;
    case WXK_DELETE: return VK_DELETE;
    case WXK_PAUSE: return KEY_PAUSE;
    case WXK_CAPITAL: return KEY_CAPSLOCK;
    case WXK_NUMLOCK: return KEY_NUMLOCK;
    case WXK_SCROLL: return KEY_SCROLLLOCK;
    case WXK_WINDOWS_LEFT: return KEY_LWIN;
    case WXK_WINDOWS_RIGHT: return KEY_RWIN;
    case WXK_WINDOWS_MENU: return KEY_APPS;
    case WXK_SNAPSHOT: return KEY_PRINTSCREEN;
    case WXK_NUMPAD_MULTIPLY: return VK_MULTIPLY;
    case WXK_NUMPAD_ADD: return VK_ADD;
    case WXK_NUMPAD_SUBTRACT: return VK_SUBTRACT;
    case WXK_NUMPAD_DIVIDE: return VK_DIVIDE;
    case WXK_NUMPAD_DECIMAL:
    case WXK_NUMPAD_DELETE:
        return KEY_NUMPAD_DECIMAL;
    case WXK_NUMPAD_INSERT: return VK_NUMPAD0;
    case WXK_NUMPAD_END: return VK_NUMPAD1;
    case WXK_NUMPAD_DOWN: return VK_NUMPAD2;
    case WXK_NUMPAD_PAGEDOWN: return VK_NUMPAD3;
    case WXK_NUMPAD_LEFT: return VK_NUMPAD4;
    case WXK_NUMPAD_BEGIN: return VK_NUMPAD5;
    case WXK_NUMPAD_RIGHT: return VK_NUMPAD6;
    case WXK_NUMPAD_HOME: return VK_NUMPAD7;
    case WXK_NUMPAD_UP: return VK_NUMPAD8;
    case WXK_NUMPAD_PAGEUP: return VK_NUMPAD9;
    case ';':
    case ':':
        return KEY_SEMICOLON;
    case '=':
    case '+':
        return KEY_EQUALS;
    case ',':
    case '<':
        return KEY_COMMA;
    case '-':
    case '_':
        return KEY_MINUS;
    case '.':
    case '>':
        return KEY_STOP;
    case '/':
    case '?':
        return KEY_SLASH;
    case '`':
    case '~':
        return KEY_TILDE;
    case '[':
    case '{':
        return KEY_OPENBRACE;
    case '\\':
    case '|':
        return KEY_BACKSLASH;
    case ']':
    case '}':
        return KEY_CLOSEBRACE;
    case '\'':
    case '"':
        return KEY_QUOTE;
    default:
        // Only letters and digits share their number with a VK. Codes 33-47
        // are punctuation characters here but navigation keys as VKs.
        if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) {
            return k;
        }
        return 0;
    }
}

}
