// c64_keymap: what each PC key does in the Symbolic and Positional layouts, the
// per-key overrides, and their saved text form. Needs no ROMs and no display.
#include "microtest.h"
#include "c64_keymap.h"
#include <string>

using namespace c64keymap;

// PC virtual-key numbers used below (as host/keys.h).
enum { VK_BACKSPACE = 8, VK_TAB_ = 9, VK_ENTER = 13, VK_ESC = 27, VK_SPACE_ = 32, VK_UP_ = 38,
       VK_F1_ = 112, VK_F2_ = 113, VK_F10_ = 121, VK_F11_ = 122, VK_F12_ = 123,
       VK_LSHIFT_ = 160, VK_RSHIFT_ = 161, VK_LMENU_ = 164, VK_LWIN_ = 91,
       VK_OPEN = 219, VK_QUOTE_ = 222 };

static bool is(const KeyResult& r, std::initializer_list<int> keys, bool restore = false) {
    if (r.restore != restore || r.count != keys.size()) return false;
    int i = 0;
    for (int k : keys) if (r.keys[i++] != k) return false;
    return true;
}

static void run_all() {
    const KeyBindings none = default_bindings();
    const auto S = KeyboardMode::Symbolic;
    const auto P = KeyboardMode::Positional;

    // ---- Symbolic ----
    CHECK(is(resolve_key(S, none, 'A', false), { K_A }));                    // letter, no shift
    CHECK(is(resolve_key(S, none, 'A', true), { K_A }));                     // upper case is the same C64 key
    CHECK(is(resolve_key(S, none, '5', false), { K_5 }));                    // digit
    CHECK(is(resolve_key(S, none, '2', true), { K_AT }));                    // Shift+2 types '@': the @ key, no C64 SHIFT
    CHECK(is(resolve_key(S, none, VK_QUOTE_, true), { K_LSHIFT, K_2 }));     // '"' is C64 SHIFT+2
    CHECK(is(resolve_key(S, none, VK_UP_, false), { K_LSHIFT, K_CRSR_UD })); // cursor up
    CHECK(is(resolve_key(S, none, VK_LSHIFT_, false), {}));                  // PC Shift alone sends nothing
    CHECK(is(resolve_key(S, none, VK_RSHIFT_, true), {}));
    CHECK(is(resolve_key(S, none, VK_ESC, false), { K_STOP }));
    CHECK(is(resolve_key(S, none, VK_TAB_, false), { K_CBM }));              // symbolic Tab is C=
    CHECK(is(resolve_key(S, none, VK_F2_, false), { K_LSHIFT, K_F1 }));
    CHECK(is(resolve_key(S, none, VK_BACKSPACE, false), { K_DEL }));

    // ---- Positional ----
    CHECK(is(resolve_key(P, none, '2', true), { K_2 }));                     // the 2 key ignores Shift ...
    CHECK(is(resolve_key(P, none, '2', false), { K_2 }));
    CHECK(is(resolve_key(P, none, VK_LSHIFT_, false), { K_LSHIFT }));        // ... the Shift keys are C64 SHIFT
    CHECK(is(resolve_key(P, none, VK_RSHIFT_, false), { K_RSHIFT }));
    CHECK(is(resolve_key(P, none, VK_OPEN, false), { K_AT }));
    CHECK(is(resolve_key(P, none, VK_TAB_, false), { K_CTRL }));
    CHECK(is(resolve_key(P, none, VK_ESC, false), { K_STOP }));
    CHECK(is(resolve_key(P, none, VK_F2_, false), { K_RSHIFT, K_F1 }));
    CHECK(is(resolve_key(P, none, VK_F1_, false), { K_F1 }));
    CHECK(is(resolve_key(P, none, VK_UP_, false), { K_RSHIFT, K_CRSR_UD }));
    CHECK(is(resolve_key(P, none, 37, false), { K_RSHIFT, K_CRSR_LR }));     // cursor left
    CHECK(is(resolve_key(P, none, 162, false), { K_CBM }));                  // left Ctrl is C=
    CHECK(is(resolve_key(P, none, 192, false), { K_LEFTARROW }));
    CHECK(is(resolve_key(P, none, 189, false), { K_PLUS }));
    CHECK(is(resolve_key(P, none, 187, false), { K_MINUS }));
    CHECK(is(resolve_key(P, none, VK_QUOTE_, false), { K_SEMICOLON }));
    CHECK(is(resolve_key(P, none, 45, false), { K_POUND }));                 // Insert
    CHECK(is(resolve_key(P, none, 33, false), { K_UPARROW }));               // PageUp
    CHECK(is(resolve_key(P, none, VK_ENTER, false), { K_RETURN }));
    CHECK(is(resolve_key(P, none, 108, false), { K_RETURN }));               // keypad Enter
    CHECK(is(resolve_key(P, none, 46, false), { K_DEL }));                   // Delete

    // ---- F12 is RESTORE by default in both layouts ----
    CHECK(is(resolve_key(S, none, VK_F12_, false), {}, true));
    CHECK(is(resolve_key(P, none, VK_F12_, true), {}, true));

    // ---- Overrides ----
    KeyBindings b = default_bindings();
    b['Q'] = action_key(K_STOP);                                             // Q -> RUN/STOP
    CHECK(is(resolve_key(S, b, 'Q', false), { K_STOP }));
    CHECK(is(resolve_key(P, b, 'Q', true), { K_STOP }));                     // wins in both layouts
    b['W'] = action_shifted_key(K_3);                                        // W -> SHIFT+3
    CHECK(is(resolve_key(S, b, 'W', false), { K_LSHIFT, K_3 }));
    b['E'] = ACTION_NONE;                                                    // E does nothing
    CHECK(is(resolve_key(S, b, 'E', false), {}));
    CHECK(is(resolve_key(P, b, 'E', false), {}));
    b['R'] = ACTION_RESTORE;
    CHECK(is(resolve_key(P, b, 'R', false), {}, true));
    b[VK_F12_] = action_key(K_A);                                            // F12 can be rebound
    CHECK(is(resolve_key(S, b, VK_F12_, false), { K_A }));
    b[VK_F12_] = ACTION_NONE;
    CHECK(is(resolve_key(P, b, VK_F12_, false), {}));
    CHECK(is(resolve_key(S, b, 300, false), {}));                            // out of range is harmless
    CHECK(is(resolve_key(S, b, -1, false), {}));

    // ---- Saved text ----
    KeyBindings c = default_bindings();
    CHECK(serialize_bindings(c).empty());
    c[27] = 64;
    c[112] = 5;
    CHECK(serialize_bindings(c) == "27:64,112:5");
    const KeyBindings back = deserialize_bindings("27:64,112:5");
    CHECK(back == c);
    CHECK(deserialize_bindings(serialize_bindings(b)) == b);                 // round trip of the bigger set
    CHECK(deserialize_bindings("") == default_bindings());
    // Garbage: only the one valid pair survives.
    const KeyBindings g = deserialize_bindings("abc,999:5,27:9999,,27:64");
    KeyBindings only = default_bindings();
    only[27] = 64;
    CHECK(g == only);
    CHECK(deserialize_bindings("27:").size() == 256);                        // no crash on odd input
    CHECK(deserialize_bindings("27:64x,:5,65:-1,66:0") == [] { KeyBindings k = default_bindings(); k[66] = 0; return k; }());
    CHECK(deserialize_bindings("27:170") == default_bindings());             // 170 is not an action

    // ---- key_is_editable ----
    CHECK(!key_is_editable(VK_F10_));
    CHECK(!key_is_editable(VK_F11_));
    CHECK(!key_is_editable(VK_LMENU_));
    CHECK(!key_is_editable(165));
    CHECK(!key_is_editable(18));
    CHECK(!key_is_editable(VK_LWIN_));
    CHECK(!key_is_editable(93));
    CHECK(key_is_editable('A'));
    CHECK(key_is_editable(VK_F12_));
    CHECK(key_is_editable(VK_LSHIFT_));
    CHECK(key_is_editable(VK_ESC));

    // ---- action_name, valid_action ----
    CHECK(action_name(ACTION_DEFAULT) == "(default)");
    CHECK(action_name(ACTION_NONE) == "(none)");
    CHECK(action_name(ACTION_RESTORE) == "RESTORE");
    CHECK(action_name(action_key(K_STOP)) == "RUN/STOP");
    CHECK(action_name(action_key(K_HOME)) == "CLR/HOME");
    CHECK(action_name(action_key(K_DEL)) == "INST/DEL");
    CHECK(action_name(action_key(K_CBM)) == "C= (Commodore)");
    CHECK(action_name(action_key(K_CRSR_LR)) == "CRSR right");
    CHECK(action_name(action_key(K_LSHIFT)) == "SHIFT (left)");
    CHECK(action_name(action_key(K_RSHIFT)) == "SHIFT (right)");
    CHECK(action_name(action_key(K_POUND)) == "\xC2\xA3");
    CHECK(action_name(action_key(K_UPARROW)) == "\xE2\x86\x91 (up arrow)");
    CHECK(action_name(action_key(K_A)) == "A");
    CHECK(action_name(action_shifted_key(K_2)) == "Shift + 2");
    CHECK(action_name(170).empty());
    CHECK(!valid_action(-2));
    CHECK(valid_action(-1));
    CHECK(valid_action(0));
    CHECK(valid_action(1));
    CHECK(valid_action(64));
    CHECK(!valid_action(65));
    CHECK(!valid_action(100));
    CHECK(valid_action(101));
    CHECK(valid_action(164));
    CHECK(!valid_action(165));
    CHECK(!valid_action(199));
    CHECK(valid_action(200));
    CHECK(!valid_action(201));
    for (int k = 0; k < C64_KEY_COUNT; ++k) CHECK(!c64_key_name(k).empty());   // all 64 keys are named

    // ---- key_label ----
    CHECK(key_label(S, none, 'A', false) == "A");
    CHECK(key_label(S, none, '2', true) == "@");
    CHECK(key_label(S, none, '2', false) == "2");
    CHECK(key_label(S, none, VK_ESC, false) == "RUN/STOP");
    CHECK(key_label(S, none, VK_F12_, false) == "RESTORE");
    CHECK(key_label(S, none, VK_LSHIFT_, false).empty());
    CHECK(key_label(S, none, VK_QUOTE_, true) == "Shift+2");
    CHECK(key_label(P, none, VK_F2_, false) == "f2");
    CHECK(key_label(P, b, 'E', false).empty());
    CHECK(key_label(P, b, 'Q', false) == "RUN/STOP");

    // ---- mode names ----
    CHECK(mode_from_name("positional") == P);
    CHECK(mode_from_name("Positional") == P);
    CHECK(mode_from_name("symbolic") == S);
    CHECK(mode_from_name("nonsense") == S);
    CHECK(std::string(mode_name(P)) == "positional");
}

TEST_MAIN()
