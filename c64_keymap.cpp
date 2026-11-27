// c64_keymap.cpp - see c64_keymap.h. Pure logic, no emulator or toolkit calls.
#include "c64_keymap.h"
#include <cstdlib>

namespace c64keymap {
namespace {

// PC virtual-key numbers (Windows values, as host/keys.h). Written out here so this
// file needs neither windows.h nor the frontend headers.
enum : int {
    V_BACK = 8, V_TAB = 9, V_RETURN = 13, V_MENU = 18, V_ESCAPE = 27, V_SPACE = 32,
    V_PRIOR = 33, V_END = 35, V_HOME = 36, V_LEFT = 37, V_UP = 38, V_RIGHT = 39, V_DOWN = 40,
    V_INSERT = 45, V_DELETE = 46, V_LWIN = 91, V_RWIN = 92, V_APPS = 93,
    V_MULTIPLY = 106, V_ADD = 107, V_ENTER_PAD = 108, V_SUBTRACT = 109, V_DIVIDE = 111,
    V_F1 = 112, V_F8 = 119, V_F10 = 121, V_F11 = 122, V_F12 = 123,
    V_LSHIFT = 160, V_RSHIFT = 161, V_LCONTROL = 162, V_RCONTROL = 163, V_LMENU = 164, V_RMENU = 165,
    V_SEMICOLON = 186, V_EQUALS = 187, V_COMMA = 188, V_MINUS = 189, V_PERIOD = 190, V_SLASH = 191,
    V_TILDE = 192, V_OPENBRACE = 219, V_BACKSLASH = 220, V_CLOSEBRACE = 221, V_QUOTE = 222
};

// Names of the 64 C64 keys, in key-number order.
const char* const key_names[C64_KEY_COUNT] = {
    "INST/DEL", "RETURN", "CRSR right", "f7",
    "f1", "f3", "f5", "CRSR down",
    "3", "W", "A", "4",
    "Z", "S", "E", "SHIFT (left)",
    "5", "R", "D", "6",
    "C", "F", "T", "X",
    "7", "Y", "G", "8",
    "B", "H", "U", "V",
    "9", "I", "J", "0",
    "M", "K", "O", "N",
    "+", "P", "L", "-",
    ".", ":", "@", ",",
    "\xC2\xA3", "*", ";", "CLR/HOME",
    "SHIFT (right)", "=", "\xE2\x86\x91 (up arrow)", "/",
    "1", "\xE2\x86\x90 (left arrow)", "CTRL", "2",
    "SPACE", "C= (Commodore)", "Q", "RUN/STOP"
};

// Shorter names for the key caps of the dialog.
const char* short_name(int key) {
    switch (key) {
    case K_LSHIFT: return "SHIFT L";
    case K_RSHIFT: return "SHIFT R";
    case K_CBM: return "C=";
    case K_UPARROW: return "\xE2\x86\x91";
    case K_LEFTARROW: return "\xE2\x86\x90";
    case K_CRSR_LR: return "CRSR \xE2\x86\x92";
    case K_CRSR_UD: return "CRSR \xE2\x86\x93";
    default: return key_names[key];
    }
}

void add(KeyResult& r, int key) { if (r.count < 4) r.keys[r.count++] = uint8_t(key); }

// The C64 keys that type one character (symbolic layout). Letters are case-insensitive.
bool char_to_keys(char ch, KeyResult& out) {
    out = KeyResult();
    if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    auto shifted = [&](int base) { add(out, K_LSHIFT); add(out, base); return true; };
    auto plain = [&](int key) { add(out, key); return true; };
    switch (ch) {
    case 'a': return plain(K_A); case 'b': return plain(K_B); case 'c': return plain(K_C);
    case 'd': return plain(K_D); case 'e': return plain(K_E); case 'f': return plain(K_F);
    case 'g': return plain(K_G); case 'h': return plain(K_H); case 'i': return plain(K_I);
    case 'j': return plain(K_J); case 'k': return plain(K_K); case 'l': return plain(K_L);
    case 'm': return plain(K_M); case 'n': return plain(K_N); case 'o': return plain(K_O);
    case 'p': return plain(K_P); case 'q': return plain(K_Q); case 'r': return plain(K_R);
    case 's': return plain(K_S); case 't': return plain(K_T); case 'u': return plain(K_U);
    case 'v': return plain(K_V); case 'w': return plain(K_W); case 'x': return plain(K_X);
    case 'y': return plain(K_Y); case 'z': return plain(K_Z);
    case '0': return plain(K_0); case '1': return plain(K_1); case '2': return plain(K_2);
    case '3': return plain(K_3); case '4': return plain(K_4); case '5': return plain(K_5);
    case '6': return plain(K_6); case '7': return plain(K_7); case '8': return plain(K_8);
    case '9': return plain(K_9);
    case ' ': return plain(K_SPACE);
    // Shifted number-row symbols (C64: shift-1..shift-9)
    case '!': return shifted(K_1);
    case '"': return shifted(K_2);          // '"' is C64 shift-2
    case '#': return shifted(K_3);
    case '$': return shifted(K_4);
    case '%': return shifted(K_5);
    case '&': return shifted(K_6);
    case '\'': return shifted(K_7);
    case '(': return shifted(K_8);
    case ')': return shifted(K_9);
    // As VICE's symbolic mapping
    case '*': return plain(K_ASTERISK);     // PC Shift+8
    case '@': return plain(K_AT);           // PC Shift+2
    case '^': return plain(K_UPARROW);
    case '`': return plain(K_LEFTARROW);
    case '\\': return plain(K_POUND);
    case '|': return shifted(K_POUND);
    case '~': return shifted(K_LEFTARROW);
    case '_': return shifted(K_MINUS);
    case '+': return plain(K_PLUS);
    case '-': return plain(K_MINUS);
    case '=': return plain(K_EQUALS);
    case ':': return plain(K_COLON);
    case ';': return plain(K_SEMICOLON);
    case ',': return plain(K_COMMA);
    case '.': return plain(K_PERIOD);
    case '/': return plain(K_SLASH);
    case '<': return shifted(K_COMMA);
    case '>': return shifted(K_PERIOD);
    case '?': return shifted(K_SLASH);
    // Brackets (PETSCII: [ = shift-:, ] = shift-;)
    case '[': return shifted(K_COLON);
    case ']': return shifted(K_SEMICOLON);
    default: break;
    }
    return false;
}

// The character a US-layout key types (symbolic layout).
bool us_key_to_char(int vk, bool shift, char& out) {
    if (vk >= 'A' && vk <= 'Z') { out = char((shift ? 'A' : 'a') + (vk - 'A')); return true; }
    if (vk >= '0' && vk <= '9') {
        static const char plain[10] = { '0','1','2','3','4','5','6','7','8','9' };
        static const char with_shift[10] = { ')','!','@','#','$','%','^','&','*','(' };
        out = shift ? with_shift[vk - '0'] : plain[vk - '0'];
        return true;
    }
    switch (vk) {
    case V_SPACE: out = ' '; return true;
    case V_MULTIPLY: out = '*'; return true;
    case V_ADD: out = '+'; return true;
    case V_SUBTRACT: out = '-'; return true;
    case V_DIVIDE: out = '/'; return true;
    case V_MINUS: out = shift ? '_' : '-'; return true;
    case V_EQUALS: out = shift ? '+' : '='; return true;
    case V_OPENBRACE: out = shift ? '{' : '['; return true;
    case V_CLOSEBRACE: out = shift ? '}' : ']'; return true;
    case V_BACKSLASH: out = shift ? '|' : '\\'; return true;
    case V_SEMICOLON: out = shift ? ':' : ';'; return true;
    case V_QUOTE: out = shift ? '"' : '\''; return true;
    case V_COMMA: out = shift ? '<' : ','; return true;
    case V_PERIOD: out = shift ? '>' : '.'; return true;
    case V_SLASH: out = shift ? '?' : '/'; return true;
    case V_TILDE: out = shift ? '~' : '`'; return true;
    default: break;
    }
    return false;
}

// Symbolic: the character the key types is what the C64 receives. PC Shift is not
// passed on; C64 SHIFT is added only when the C64 character needs it.
KeyResult symbolic(int vk, bool shift) {
    KeyResult r;
    switch (vk) {
    case V_ESCAPE: add(r, K_STOP); return r;
    case V_TAB: add(r, K_CBM); return r;
    case V_LCONTROL: case V_RCONTROL: add(r, K_CTRL); return r;
    case V_RETURN: case V_ENTER_PAD: add(r, K_RETURN); return r;
    case V_BACK: add(r, K_DEL); return r;
    case V_HOME: add(r, K_HOME); return r;
    case V_END: add(r, K_LEFTARROW); return r;
    case V_PRIOR: add(r, K_UPARROW); return r;
    case V_INSERT: add(r, K_LSHIFT); add(r, K_DEL); return r;       // C64 insert is SHIFT + INST/DEL
    case V_UP: add(r, K_LSHIFT); add(r, K_CRSR_UD); return r;
    case V_DOWN: add(r, K_CRSR_UD); return r;
    case V_LEFT: add(r, K_LSHIFT); add(r, K_CRSR_LR); return r;
    case V_RIGHT: add(r, K_CRSR_LR); return r;
    default: break;
    }
    if (vk >= V_F1 && vk <= V_F8) {                  // the C64 has four function keys; SHIFT gives the even ones
        static const uint8_t fkeys[4] = { K_F1, K_F3, K_F5, K_F7 };
        const int n = vk - V_F1;
        if (n & 1) add(r, K_LSHIFT);
        add(r, fkeys[n >> 1]);
        return r;
    }
    char ch = 0;
    if (us_key_to_char(vk, shift, ch)) char_to_keys(ch, r);
    return r;
}

// Positional: each PC key is the C64 key in the same place on a US keyboard, and the
// PC Shift keys are the C64 SHIFT keys.
KeyResult positional(int vk) {
    KeyResult r;
    if (vk >= 'A' && vk <= 'Z') {
        static const uint8_t letters[26] = { K_A, K_B, K_C, K_D, K_E, K_F, K_G, K_H, K_I, K_J, K_K, K_L, K_M,
                                             K_N, K_O, K_P, K_Q, K_R, K_S, K_T, K_U, K_V, K_W, K_X, K_Y, K_Z };
        add(r, letters[vk - 'A']);
        return r;
    }
    if (vk >= '0' && vk <= '9') {
        static const uint8_t digits[10] = { K_0, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9 };
        add(r, digits[vk - '0']);
        return r;
    }
    if (vk >= V_F1 && vk <= V_F8) {
        static const uint8_t fkeys[4] = { K_F1, K_F3, K_F5, K_F7 };
        const int n = vk - V_F1;
        if (n & 1) add(r, K_RSHIFT);
        add(r, fkeys[n >> 1]);
        return r;
    }
    switch (vk) {
    case V_TILDE: add(r, K_LEFTARROW); break;
    case V_MINUS: add(r, K_PLUS); break;
    case V_EQUALS: add(r, K_MINUS); break;
    case V_BACK: case V_DELETE: add(r, K_DEL); break;
    case V_INSERT: add(r, K_POUND); break;
    case V_HOME: add(r, K_HOME); break;
    case V_TAB: add(r, K_CTRL); break;
    case V_OPENBRACE: add(r, K_AT); break;
    case V_CLOSEBRACE: add(r, K_ASTERISK); break;
    case V_BACKSLASH: add(r, K_EQUALS); break;
    case V_PRIOR: add(r, K_UPARROW); break;
    case V_SEMICOLON: add(r, K_COLON); break;
    case V_QUOTE: add(r, K_SEMICOLON); break;
    case V_RETURN: case V_ENTER_PAD: add(r, K_RETURN); break;
    case V_COMMA: add(r, K_COMMA); break;
    case V_PERIOD: add(r, K_PERIOD); break;
    case V_SLASH: add(r, K_SLASH); break;
    case V_SPACE: add(r, K_SPACE); break;
    case V_LSHIFT: add(r, K_LSHIFT); break;
    case V_RSHIFT: add(r, K_RSHIFT); break;
    case V_LCONTROL: add(r, K_CBM); break;
    case V_ESCAPE: add(r, K_STOP); break;
    case V_RIGHT: add(r, K_CRSR_LR); break;
    case V_DOWN: add(r, K_CRSR_UD); break;
    case V_LEFT: add(r, K_RSHIFT); add(r, K_CRSR_LR); break;
    case V_UP: add(r, K_RSHIFT); add(r, K_CRSR_UD); break;
    default: break;
    }
    return r;
}

bool is_shift_key(int key) { return key == K_LSHIFT || key == K_RSHIFT; }

}  // namespace

bool valid_action(int action) {
    return action == ACTION_DEFAULT || action == ACTION_NONE || action == ACTION_RESTORE ||
           (action >= ACTION_KEY_BASE && action < ACTION_KEY_BASE + C64_KEY_COUNT) ||
           (action >= ACTION_SHIFT_KEY_BASE && action < ACTION_SHIFT_KEY_BASE + C64_KEY_COUNT);
}

std::string c64_key_name(int c64_key) {
    return c64_key >= 0 && c64_key < C64_KEY_COUNT ? key_names[c64_key] : "";
}

std::string action_name(int action) {
    if (!valid_action(action)) return "";
    if (action == ACTION_DEFAULT) return "(default)";
    if (action == ACTION_NONE) return "(none)";
    if (action == ACTION_RESTORE) return "RESTORE";
    if (action >= ACTION_SHIFT_KEY_BASE) return "Shift + " + c64_key_name(action - ACTION_SHIFT_KEY_BASE);
    return c64_key_name(action - ACTION_KEY_BASE);
}

KeyBindings default_bindings() {
    KeyBindings b;
    b.fill(ACTION_DEFAULT);
    return b;
}

KeyResult resolve_key(KeyboardMode mode, const KeyBindings& bindings, int vk, bool shift_held) {
    KeyResult r;
    if (vk < 0 || vk >= 256) return r;
    const int action = bindings[vk];
    if (action != ACTION_DEFAULT && valid_action(action)) {
        if (action == ACTION_RESTORE) r.restore = true;
        else if (action >= ACTION_SHIFT_KEY_BASE) { add(r, K_LSHIFT); add(r, action - ACTION_SHIFT_KEY_BASE); }
        else if (action >= ACTION_KEY_BASE) add(r, action - ACTION_KEY_BASE);
        return r;
    }
    if (vk == V_F12) { r.restore = true; return r; }
    return mode == KeyboardMode::Positional ? positional(vk) : symbolic(vk, shift_held);
}

std::string serialize_bindings(const KeyBindings& bindings) {
    std::string text;
    for (int vk = 0; vk < 256; ++vk) {
        if (bindings[vk] == ACTION_DEFAULT) continue;
        if (!text.empty()) text += ',';
        text += std::to_string(vk) + ':' + std::to_string(bindings[vk]);
    }
    return text;
}

KeyBindings deserialize_bindings(const std::string& text) {
    KeyBindings b = default_bindings();
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find(',', pos);
        if (end == std::string::npos) end = text.size();
        const std::string pair = text.substr(pos, end - pos);
        pos = end + 1;
        const size_t colon = pair.find(':');
        if (colon == std::string::npos) continue;
        const std::string a = pair.substr(0, colon), c = pair.substr(colon + 1);
        char* stop = nullptr;
        const long vk = std::strtol(a.c_str(), &stop, 10);
        if (a.empty() || *stop != '\0') continue;
        const long action = std::strtol(c.c_str(), &stop, 10);
        if (c.empty() || *stop != '\0') continue;
        if (vk < 0 || vk > 255 || action < -1 || action > 1000 || !valid_action(int(action))) continue;
        b[size_t(vk)] = int(action);
    }
    return b;
}

bool key_is_editable(int vk) {
    if (vk < 0 || vk >= 256) return false;
    switch (vk) {
    case V_F10: case V_F11: case V_MENU: case V_LMENU: case V_RMENU:
    case V_LWIN: case V_RWIN: case V_APPS:
        return false;
    default: return true;
    }
}

std::string key_label(KeyboardMode mode, const KeyBindings& bindings, int vk, bool shift_held) {
    const KeyResult r = resolve_key(mode, bindings, vk, shift_held);
    if (r.restore) return "RESTORE";
    if (r.count == 0) return "";
    if (r.count == 1) return short_name(r.keys[0]);
    if (r.count == 2 && is_shift_key(r.keys[0])) {
        const int k = r.keys[1];
        // SHIFT turns the f1/f3/f5/f7 keys into f2/f4/f6/f8 and the cursor keys around.
        if (k == K_F1) return "f2";
        if (k == K_F3) return "f4";
        if (k == K_F5) return "f6";
        if (k == K_F7) return "f8";
        if (k == K_CRSR_LR) return "CRSR \xE2\x86\x90";
        if (k == K_CRSR_UD) return "CRSR \xE2\x86\x91";
        if (k == K_DEL) return "INSERT";           // SHIFT + INST/DEL
        if (k == K_HOME) return "CLR";             // SHIFT + CLR/HOME
        return std::string("Shift+") + short_name(k);
    }
    std::string text;
    for (int i = 0; i < r.count; ++i) { if (i) text += '+'; text += short_name(r.keys[i]); }
    return text;
}

const char* mode_name(KeyboardMode mode) { return mode == KeyboardMode::Positional ? "positional" : "symbolic"; }

KeyboardMode mode_from_name(const std::string& name) {
    std::string lower;
    for (char c : name) lower += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return lower == "positional" ? KeyboardMode::Positional : KeyboardMode::Symbolic;
}

}  // namespace c64keymap
