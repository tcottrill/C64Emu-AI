#pragma once
// Settings > Keyboard: the layout (Symbolic or Positional) and what each PC key does on the
// C64. A picture of a US PC keyboard made of buttons; click a key and choose its action.
// Modal. Everything edits a draft copy: the owner reads mode() and bindings() after OK and
// sends them to the emulator; Cancel changes nothing. The key caps show what typing the key
// does, from c64keymap::key_label, so the picture is exactly what live input will do.
#include "c64_keymap.h"
#include <wx/dialog.h>
#include <array>
#include <map>
#include <string>
#include <vector>

class wxButton;
class wxCheckBox;
class wxChoice;
class wxStaticText;

namespace frontend {

class KeyboardDialog : public wxDialog {
public:
    // mode: c64keymap::KeyboardMode as an int. bindings: the saved text (serialize_bindings).
    // joystick_vks: the five keys of the current joystick key scheme; they cannot be rebound.
    KeyboardDialog(wxWindow* parent, int mode, const std::string& bindings, const std::array<int, 5>& joystick_vks);
    int mode() const { return static_cast<int>(mode_); }
    std::string bindings() const { return c64keymap::serialize_bindings(draft_); }
private:
    void refresh_cap(int vk);
    void refresh_all();
    void select_key(int vk);
    void show_help();
    bool joystick_key(int vk) const;
    c64keymap::KeyboardMode mode_;
    c64keymap::KeyBindings draft_;
    std::array<int, 5> joystick_;
    int selected_ = -1;
    wxChoice* layout_ = nullptr;
    wxStaticText* help_ = nullptr;
    wxStaticText* selected_text_ = nullptr;
    wxChoice* action_ = nullptr;
    wxCheckBox* shifted_ = nullptr;
    std::map<int, wxButton*> caps_;
    std::map<int, std::string> names_;     // PC key name (UTF-8) per virtual key
    std::vector<int> actions_;             // action number of each entry of the Action choice
};

}
