#include "keyboard_dialog.h"
#include <wx/wx.h>
#include <wx/display.h>
#include <wx/gbsizer.h>
#include <wx/scrolwin.h>
#include <algorithm>

namespace frontend {
namespace {

using namespace c64keymap;

// One key of the picture. Columns are quarters of a standard key (1u = 4 columns), so every
// size of key on a real keyboard is a whole number of columns.
struct KeyDef { int vk; const char* name; int row, col, span; };
const char* const up_arrow = "\xE2\x86\x91";
const char* const down_arrow = "\xE2\x86\x93";
const char* const left_arrow = "\xE2\x86\x90";
const char* const right_arrow = "\xE2\x86\x92";

// Rows: 0 function keys, 1 numbers, 2 QWERTY, 3 ASDF, 4 ZXCV, 5 bottom row. The block on the
// right (columns 62..73) is the navigation cluster and the cursor keys.
const KeyDef key_defs[] = {
    {27,"Esc",0,0,4}, {112,"F1",0,8,4}, {113,"F2",0,12,4}, {114,"F3",0,16,4}, {115,"F4",0,20,4},
    {116,"F5",0,26,4}, {117,"F6",0,30,4}, {118,"F7",0,34,4}, {119,"F8",0,38,4},
    {120,"F9",0,44,4}, {121,"F10",0,48,4}, {122,"F11",0,52,4}, {123,"F12",0,56,4},
    {192,"`",1,0,4}, {'1',"1",1,4,4}, {'2',"2",1,8,4}, {'3',"3",1,12,4}, {'4',"4",1,16,4}, {'5',"5",1,20,4},
    {'6',"6",1,24,4}, {'7',"7",1,28,4}, {'8',"8",1,32,4}, {'9',"9",1,36,4}, {'0',"0",1,40,4},
    {189,"-",1,44,4}, {187,"=",1,48,4}, {8,"Backspace",1,52,8},
    {9,"Tab",2,0,6}, {'Q',"Q",2,6,4}, {'W',"W",2,10,4}, {'E',"E",2,14,4}, {'R',"R",2,18,4}, {'T',"T",2,22,4},
    {'Y',"Y",2,26,4}, {'U',"U",2,30,4}, {'I',"I",2,34,4}, {'O',"O",2,38,4}, {'P',"P",2,42,4},
    {219,"[",2,46,4}, {221,"]",2,50,4}, {220,"\\",2,54,6},
    {20,"Caps",3,0,7}, {'A',"A",3,7,4}, {'S',"S",3,11,4}, {'D',"D",3,15,4}, {'F',"F",3,19,4}, {'G',"G",3,23,4},
    {'H',"H",3,27,4}, {'J',"J",3,31,4}, {'K',"K",3,35,4}, {'L',"L",3,39,4},
    {186,";",3,43,4}, {222,"'",3,47,4}, {13,"Enter",3,51,9},
    {160,"Shift",4,0,9}, {'Z',"Z",4,9,4}, {'X',"X",4,13,4}, {'C',"C",4,17,4}, {'V',"V",4,21,4}, {'B',"B",4,25,4},
    {'N',"N",4,29,4}, {'M',"M",4,33,4}, {188,",",4,37,4}, {190,".",4,41,4}, {191,"/",4,45,4}, {161,"Shift",4,49,11},
    {162,"Ctrl",5,0,5}, {91,"Win",5,5,5}, {164,"Alt",5,10,5}, {32,"Space",5,15,25},
    {165,"Alt",5,40,5}, {92,"Win",5,45,5}, {93,"Menu",5,50,5}, {163,"Ctrl",5,55,5},
    {45,"Ins",1,62,4}, {36,"Home",1,66,4}, {33,"PgUp",1,70,4},
    {46,"Del",2,62,4}, {35,"End",2,66,4}, {34,"PgDn",2,70,4},
    {38,nullptr,4,66,4},
    {37,nullptr,5,62,4}, {40,nullptr,5,66,4}, {39,nullptr,5,70,4},
};
const int total_columns = 74;
const int ruler_row = 0;              // grid row of the column-width spacers
const int first_key_row = 1;          // grid row of key row 0 (a thin gap follows the function row)

// What a key the program uses itself does, shown on its disabled key cap.
const char* purpose(int vk) {
    switch (vk) {
    case 121: return "Release mouse";
    case 122: return "Warp";
    case 18: case 164: case 165: return "Menu";
    case 91: case 92: case 93: return "System";
    default: return "";
    }
}

}  // namespace

bool KeyboardDialog::joystick_key(int vk) const {
    return std::find(joystick_.begin(), joystick_.end(), vk) != joystick_.end();
}

KeyboardDialog::KeyboardDialog(wxWindow* parent, int mode, const std::string& bindings, const std::array<int, 5>& joystick_vks)
    : wxDialog(parent, wxID_ANY, "Keyboard", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      mode_(mode == static_cast<int>(KeyboardMode::Positional) ? KeyboardMode::Positional : KeyboardMode::Symbolic),
      draft_(deserialize_bindings(bindings)), joystick_(joystick_vks) {
    auto* outer = new wxBoxSizer(wxVERTICAL);

    auto* layout_row = new wxBoxSizer(wxHORIZONTAL);
    layout_row->Add(new wxStaticText(this, wxID_ANY, "Layout"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    layout_ = new wxChoice(this, wxID_ANY);
    layout_->Append("Symbolic (the character on your key)");
    layout_->Append("Positional (same place as on a C64)");
    layout_->SetSelection(static_cast<int>(mode_));
    layout_row->Add(layout_, 1, wxALIGN_CENTER_VERTICAL);
    outer->Add(layout_row, 0, wxEXPAND | wxALL, FromDIP(10));
    help_ = new wxStaticText(this, wxID_ANY, "");
    outer->Add(help_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // The keyboard: a grid of key caps. A ruler row of thin spacers gives every column the same
    // width, so keys that span several columns come out exactly as wide as the keys above them.
    auto* scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL | wxVSCROLL | wxBORDER_THEME);
    scroll->SetScrollRate(FromDIP(10), FromDIP(10));
    const int column = FromDIP(14), key_height = FromDIP(42);
    auto* grid = new wxGridBagSizer(0, 0);
    for (int c = 0; c < total_columns; ++c) grid->Add(column, 0, wxGBPosition(ruler_row, c));
    grid->Add(1, FromDIP(8), wxGBPosition(first_key_row + 1, 0));           // gap under the function keys
    const wxFont cap_font = scroll->GetFont().Smaller();
    for (const KeyDef& def : key_defs) {
        std::string name = def.name ? def.name : "";
        if (!def.name) name = def.vk == 38 ? up_arrow : def.vk == 40 ? down_arrow : def.vk == 37 ? left_arrow : right_arrow;
        names_[def.vk] = name;
        auto* cap = new wxButton(scroll, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        cap->SetFont(cap_font);
        cap->SetMinSize(wxSize(1, key_height));
        const int row = first_key_row + def.row + (def.row > 0 ? 1 : 0);   // +1: the gap row
        grid->Add(cap, wxGBPosition(row, def.col), wxGBSpan(1, def.span), wxEXPAND | wxALL, FromDIP(1));
        caps_[def.vk] = cap;
        const int vk = def.vk;
        cap->Bind(wxEVT_BUTTON, [this, vk](wxCommandEvent&) { select_key(vk); });
    }
    scroll->SetSizer(grid);
    const wxSize full = grid->GetMinSize();
    // As large as the picture, but never more than the screen: then it scrolls.
    const wxRect area = wxDisplay(wxDisplay::GetFromWindow(parent ? parent : this)).GetClientArea();
    scroll->SetMinSize(wxSize(std::min(full.x + FromDIP(4), area.width - FromDIP(60)),
                              std::min(full.y + FromDIP(4), std::max(FromDIP(200), area.height - FromDIP(330)))));
    scroll->SetVirtualSize(full);
    outer->Add(scroll, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    auto* action_row = new wxBoxSizer(wxHORIZONTAL);
    shifted_ = new wxCheckBox(this, wxID_ANY, "Show shifted");
    action_row->Add(shifted_, 0, wxALIGN_CENTER_VERTICAL);
    action_row->AddStretchSpacer();
    selected_text_ = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE);
    selected_text_->SetMinSize(wxSize(FromDIP(260), -1));
    action_row->Add(selected_text_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    action_row->Add(new wxStaticText(this, wxID_ANY, "Action"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    action_ = new wxChoice(this, wxID_ANY);
    actions_.push_back(ACTION_DEFAULT);
    actions_.push_back(ACTION_NONE);
    for (int k = 0; k < C64_KEY_COUNT; ++k) actions_.push_back(action_key(k));
    for (int k = 0; k < C64_KEY_COUNT; ++k) actions_.push_back(action_shifted_key(k));
    actions_.push_back(ACTION_RESTORE);
    for (int action : actions_) action_->Append(wxString::FromUTF8(action_name(action).c_str()));
    action_->SetMinSize(wxSize(FromDIP(190), -1));
    action_->Disable();
    action_row->Add(action_, 0, wxALIGN_CENTER_VERTICAL);
    outer->Add(action_row, 0, wxEXPAND | wxALL, FromDIP(10));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* defaults = new wxButton(this, wxID_ANY, "Restore Defaults");
    buttons->Add(defaults);
    buttons->AddStretchSpacer();
    auto* ok = new wxButton(this, wxID_OK, "OK");
    auto* cancel = new wxButton(this, wxID_CANCEL, "Cancel");
    buttons->Add(ok);
    buttons->Add(cancel, 0, wxLEFT, FromDIP(8));
    outer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    ok->SetDefault();
    SetAffirmativeId(wxID_OK);
    SetEscapeId(wxID_CANCEL);

    layout_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        mode_ = layout_->GetSelection() == 1 ? KeyboardMode::Positional : KeyboardMode::Symbolic;
        show_help();
        refresh_all();
    });
    shifted_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { refresh_all(); });
    action_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        const int index = action_->GetSelection();
        if (selected_ < 0 || index < 0 || index >= static_cast<int>(actions_.size())) return;
        draft_[selected_] = actions_[index];
        refresh_cap(selected_);
    });
    defaults->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        draft_ = default_bindings();
        refresh_all();
        if (selected_ >= 0) select_key(selected_);
    });

    SetSizerAndFit(outer);
    show_help();
    help_->Wrap(GetClientSize().x - FromDIP(20));
    refresh_all();
    select_key(-1);
    Fit();
    CentreOnParent();
}

void KeyboardDialog::show_help() {
    const bool positional = mode_ == KeyboardMode::Positional;
    help_->SetLabel(positional
        ? "Each key is the C64 key in the same place, and the PC Shift keys are the C64 SHIFT keys. "
          "A dot marks a key you changed. Click a key to change what it does."
        : "The character on your key is what the C64 gets: Shift+2 types @, Shift+' types a quote. "
          "A dot marks a key you changed. Click a key to change what it does.");
    help_->Wrap(std::max(FromDIP(300), GetClientSize().x - FromDIP(20)));
    Layout();
}

void KeyboardDialog::refresh_cap(int vk) {
    auto found = caps_.find(vk);
    if (found == caps_.end()) return;
    wxButton* cap = found->second;
    const bool editable = key_is_editable(vk) && !joystick_key(vk);
    std::string name = names_[vk], second;
    if (!editable) {
        second = joystick_key(vk) && key_is_editable(vk) ? "Joystick" : purpose(vk);
    } else {
        second = key_label(mode_, draft_, vk, shifted_ && shifted_->GetValue());
        if (draft_[vk] != ACTION_DEFAULT) {
            name += " \xE2\x97\x8F";
            if (second.empty()) second = "(none)";
        }
    }
    cap->SetLabel(wxString::FromUTF8(name.c_str()) + "\n" + wxString::FromUTF8(second.c_str()));
    cap->Enable(editable);
    if (!editable)
        cap->SetToolTip(second == "Joystick" ? "Used as a joystick key (Settings > Joystick Keys)" : "Used by the emulator itself");
    wxFont font = cap->GetFont();
    const wxFontWeight weight = vk == selected_ ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL;
    if (font.GetWeight() != weight) { font.SetWeight(weight); cap->SetFont(font); }   // the selected key is bold
}

void KeyboardDialog::refresh_all() {
    for (const auto& item : caps_) refresh_cap(item.first);
}

void KeyboardDialog::select_key(int vk) {
    const int previous = selected_;
    selected_ = vk;
    if (previous >= 0) refresh_cap(previous);
    if (vk < 0 || !caps_.count(vk)) {
        selected_ = -1;
        selected_text_->SetLabel("No key selected: click a key above");
        action_->SetSelection(wxNOT_FOUND);
        action_->Disable();
        return;
    }
    refresh_cap(vk);
    selected_text_->SetLabel(wxString::FromUTF8(("Selected key: " + names_[vk]).c_str()));
    const auto at = std::find(actions_.begin(), actions_.end(), draft_[vk]);
    action_->SetSelection(at == actions_.end() ? 0 : static_cast<int>(at - actions_.begin()));
    action_->Enable();
}

}
