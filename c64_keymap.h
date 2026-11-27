// c64_keymap.h - what each PC key does on the C64 keyboard.
//
// Pure logic: no wxWidgets, no emulator calls, no state shared between threads.
// The emulation thread (live input) and the keyboard dialog (key cap preview)
// both go through resolve_key(), so the dialog shows what typing will do.
//
// Keys are numbered like host/keys.h and the Windows virtual keys (0..255).
// The C64 keys are numbered as C64Keyboard::KeyCode in commodore64.h
// (row*8+col, 0..63); c64_emu.cpp checks that the two agree.
#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace c64keymap {

enum class KeyboardMode { Symbolic, Positional };

// The C64 matrix keys, same numbers as C64Keyboard::KeyCode.
enum C64Key : uint8_t {
    K_DEL = 0x00, K_RETURN = 0x01, K_CRSR_LR = 0x02, K_F7 = 0x03,
    K_F1 = 0x04, K_F3 = 0x05, K_F5 = 0x06, K_CRSR_UD = 0x07,
    K_3 = 0x08, K_W = 0x09, K_A = 0x0A, K_4 = 0x0B,
    K_Z = 0x0C, K_S = 0x0D, K_E = 0x0E, K_LSHIFT = 0x0F,
    K_5 = 0x10, K_R = 0x11, K_D = 0x12, K_6 = 0x13,
    K_C = 0x14, K_F = 0x15, K_T = 0x16, K_X = 0x17,
    K_7 = 0x18, K_Y = 0x19, K_G = 0x1A, K_8 = 0x1B,
    K_B = 0x1C, K_H = 0x1D, K_U = 0x1E, K_V = 0x1F,
    K_9 = 0x20, K_I = 0x21, K_J = 0x22, K_0 = 0x23,
    K_M = 0x24, K_K = 0x25, K_O = 0x26, K_N = 0x27,
    K_PLUS = 0x28, K_P = 0x29, K_L = 0x2A, K_MINUS = 0x2B,
    K_PERIOD = 0x2C, K_COLON = 0x2D, K_AT = 0x2E, K_COMMA = 0x2F,
    K_POUND = 0x30, K_ASTERISK = 0x31, K_SEMICOLON = 0x32, K_HOME = 0x33,
    K_RSHIFT = 0x34, K_EQUALS = 0x35, K_UPARROW = 0x36, K_SLASH = 0x37,
    K_1 = 0x38, K_LEFTARROW = 0x39, K_CTRL = 0x3A, K_2 = 0x3B,
    K_SPACE = 0x3C, K_CBM = 0x3D, K_Q = 0x3E, K_STOP = 0x3F
};
constexpr int C64_KEY_COUNT = 64;

// What one PC key does, as an int that is saved in the ini.
constexpr int ACTION_DEFAULT = -1;          // the layout's built-in mapping
constexpr int ACTION_NONE = 0;              // the key does nothing
constexpr int ACTION_KEY_BASE = 1;          // 1..64: C64 key (KeyCode + 1)
constexpr int ACTION_SHIFT_KEY_BASE = 101;  // 101..164: the same key with C64 SHIFT held
constexpr int ACTION_RESTORE = 200;

constexpr int action_key(int c64_key) { return ACTION_KEY_BASE + c64_key; }
constexpr int action_shifted_key(int c64_key) { return ACTION_SHIFT_KEY_BASE + c64_key; }

bool valid_action(int action);
// Readable label with the C64 key names, UTF-8 ("RUN/STOP", "Shift + 2", "(default)").
std::string action_name(int action);
// The C64 key name alone ("RUN/STOP", "A", "£"), UTF-8. Empty when out of range.
std::string c64_key_name(int c64_key);

// Indexed by PC virtual-key number; ACTION_DEFAULT unless the user overrode it.
using KeyBindings = std::array<int, 256>;
KeyBindings default_bindings();

struct KeyResult {
    uint8_t count = 0;
    uint8_t keys[4] = {0, 0, 0, 0};    // C64 key numbers to hold down
    bool restore = false;               // the RESTORE key (NMI), not a matrix key
};

// The one resolver. shift_held: a PC Shift key is down (it matters in Symbolic
// mode only; in Positional mode the Shift keys are C64 SHIFT keys themselves).
KeyResult resolve_key(KeyboardMode mode, const KeyBindings& bindings, int vk, bool shift_held);

// One line: only the non-default entries as "vk:action" pairs, comma separated.
std::string serialize_bindings(const KeyBindings& bindings);
// Forgiving: malformed pairs, out-of-range keys and invalid actions are skipped.
KeyBindings deserialize_bindings(const std::string& text);

// False for keys the program itself uses: F10, F11, Alt, the Windows and menu keys.
bool key_is_editable(int vk);

// Short text for a key cap: what resolve_key gives, "" when the key does nothing.
std::string key_label(KeyboardMode mode, const KeyBindings& bindings, int vk, bool shift_held);

// Saved name of a mode ("symbolic" / "positional") and the parser (unknown -> Symbolic).
const char* mode_name(KeyboardMode mode);
KeyboardMode mode_from_name(const std::string& name);

}  // namespace c64keymap
