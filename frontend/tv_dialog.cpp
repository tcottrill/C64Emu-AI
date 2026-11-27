#include "tv_dialog.h"
#include <wx/wx.h>
#include <wx/spinctrl.h>
#include <wx/scrolwin.h>
#include <algorithm>
#include <wx/textdlg.h>
#include <wx/utils.h>
#include <cmath>
#include <filesystem>

namespace frontend {

TvDialog::TvDialog(wxWindow* parent, GlView& view, std::function<void()> on_change)
    : wxDialog(parent, wxID_ANY, "TV Settings", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      view_(view), on_change_(std::move(on_change)) {
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(new wxStaticText(this, wxID_ANY, "These settings apply to the TV screen type."), 0, wxALL, FromDIP(10));

    auto* preset_row = new wxBoxSizer(wxHORIZONTAL);
    preset_row->Add(new wxStaticText(this, wxID_ANY, "Preset"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    preset_ = new wxChoice(this, wxID_ANY);     // filled by reload_presets
    preset_row->Add(preset_, 1, wxALIGN_CENTER_VERTICAL);
    save_as_ = new wxButton(this, wxID_ANY, "Save As...");
    delete_ = new wxButton(this, wxID_ANY, "Delete");
    preset_row->Add(save_as_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
    preset_row->Add(delete_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
    outer->Add(preset_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // Sixteen rows do not fit a small screen: the grid scrolls.
    auto* scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_THEME);
    scroll->SetScrollRate(0, FromDIP(12));
    auto* grid = new wxFlexGridSizer(3, FromDIP(8), FromDIP(8));
    grid->AddGrowableCol(1);
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const GlView::TvKnob& knob = GlView::tv_knob(i);
        grid->Add(new wxStaticText(scroll, wxID_ANY, knob.label), 0, wxALIGN_CENTER_VERTICAL);
        sliders_[i] = new wxSlider(scroll, wxID_ANY, 0, 0, 1000, wxDefaultPosition, FromDIP(wxSize(220, -1)));
        spins_[i] = new wxSpinCtrlDouble(scroll, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(90, -1)),
                                         wxSP_ARROW_KEYS, knob.low, knob.high, view_.tv_value(i), knob.step);
        spins_[i]->SetDigits(2);
        grid->Add(sliders_[i], 1, wxEXPAND);
        grid->Add(spins_[i], 0, wxALIGN_CENTER_VERTICAL);
        sliders_[i]->Bind(wxEVT_SLIDER, [this, i](wxCommandEvent&) {
            const GlView::TvKnob& k = GlView::tv_knob(i);
            changed(i, k.low + (k.high - k.low) * sliders_[i]->GetValue() / 1000.0f);
        });
        spins_[i]->Bind(wxEVT_SPINCTRLDOUBLE, [this, i](wxSpinDoubleEvent&) { changed(i, static_cast<float>(spins_[i]->GetValue())); });
        spins_[i]->Bind(wxEVT_KILL_FOCUS, [this, i](wxFocusEvent& event) {
            if (std::fabs(spins_[i]->GetValue() - view_.tv_value(i)) > 0.0051) changed(i, static_cast<float>(spins_[i]->GetValue()));
            event.Skip();
        });
    }
    auto* grid_box = new wxBoxSizer(wxVERTICAL);
    grid_box->Add(grid, 1, wxEXPAND | wxALL, FromDIP(8));
    scroll->SetSizer(grid_box);
    // About twelve rows are visible at first; the rest are a scroll away.
    const wxSize full = grid_box->GetMinSize();
    scroll->SetMinSize(wxSize(full.x + wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this), std::min(full.y, FromDIP(400))));
    outer->Add(scroll, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* defaults = new wxButton(this, wxID_ANY, "Restore Defaults");
    buttons->Add(defaults);
    auto* open_folder = new wxButton(this, wxID_ANY, "Open Presets Folder");
    buttons->Add(open_folder, 0, wxLEFT, FromDIP(8));
    buttons->AddStretchSpacer();
    auto* close = new wxButton(this, wxID_CLOSE, "Close");
    buttons->Add(close);
    outer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(outer);
    SetMinSize(wxSize(GetSize().x, FromDIP(260)));

    preset_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        const int choice = preset_->GetSelection();
        if (choice <= 0) { update_buttons(); return; }
        if (choice <= GlView::tv_preset_count) {
            view_.apply_tv_preset(choice - 1);
        } else {
            const int user = user_index();
            if (user < 0) return;
            for (int i = 0; i < GlView::tv_knob_count; ++i) view_.set_tv_value(i, user_[user].values[i]);
        }
        show_values();
        update_buttons();       // the choice stays on what the user picked
        if (on_change_) on_change_();
    });
    save_as_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_as(); });
    delete_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { delete_selected(); });
    open_folder->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const std::string folder = tv_preset_folder();
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
        wxLaunchDefaultApplication(wxString::FromUTF8(folder.c_str()));
    });
    defaults->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        view_.reset_tv_values();
        sync();
        if (on_change_) on_change_();
    });
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Hide(); });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) { Hide(); });
    sync();
}

void TvDialog::changed(int index, float value) {
    view_.set_tv_value(index, value);
    const float actual = view_.tv_value(index);
    const GlView::TvKnob& k = GlView::tv_knob(index);
    sliders_[index]->SetValue(static_cast<int>(std::lround((actual - k.low) * 1000.0f / (k.high - k.low))));
    spins_[index]->SetValue(actual);
    preset_->SetSelection(0);       // a hand-moved slider is a custom setting
    update_buttons();
    if (on_change_) on_change_();
}

void TvDialog::show_values() {
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const GlView::TvKnob& k = GlView::tv_knob(i);
        const float value = view_.tv_value(i);
        sliders_[i]->SetValue(static_cast<int>(std::lround((value - k.low) * 1000.0f / (k.high - k.low))));
        spins_[i]->SetValue(value);
    }
}

void TvDialog::sync() {
    show_values();
    reload_presets();
    select_matching();
}

void TvDialog::reload_presets() {
    user_ = load_tv_presets();
    preset_->Freeze();
    preset_->Clear();
    preset_->Append("Custom");
    for (int i = 0; i < GlView::tv_preset_count; ++i) preset_->Append(GlView::tv_preset_name(i));
    for (const TvPreset& p : user_) preset_->Append(wxString::FromUTF8(p.name.c_str()));
    preset_->Thaw();
}

// Built-in presets match exactly; a user preset is stored with three decimals, so it matches within that.
void TvDialog::select_matching() {
    int selection = view_.matching_tv_preset() + 1;     // -1 (none) selects "Custom"
    if (selection == 0) {
        for (size_t p = 0; p < user_.size() && selection == 0; ++p) {
            bool same = true;
            for (int i = 0; i < GlView::tv_knob_count && same; ++i) same = std::fabs(user_[p].values[i] - view_.tv_value(i)) <= 0.0006f;
            if (same) selection = 1 + GlView::tv_preset_count + int(p);
        }
    }
    preset_->SetSelection(selection);
    update_buttons();
}

int TvDialog::user_index() const {
    const int user = preset_->GetSelection() - 1 - GlView::tv_preset_count;
    return user >= 0 && user < int(user_.size()) ? user : -1;
}

void TvDialog::update_buttons() { delete_->Enable(user_index() >= 0); }

void TvDialog::save_as() {
    const int selected = user_index();
    wxTextEntryDialog ask(this, "Name for the TV preset:", "Save Preset", selected >= 0 ? wxString::FromUTF8(user_[selected].name.c_str()) : wxString());
    if (ask.ShowModal() != wxID_OK) return;
    wxString name = ask.GetValue();
    name.Trim(true).Trim(false);
    if (name.empty()) return;
    if (name.CmpNoCase("Custom") == 0) {
        wxMessageBox("\"Custom\" is the name of the unsaved setting. Please choose another name.", "Save Preset", wxOK | wxICON_INFORMATION, this);
        return;
    }
    for (int i = 0; i < GlView::tv_preset_count; ++i)
        if (name.CmpNoCase(GlView::tv_preset_name(i)) == 0) {
            wxMessageBox("\"" + name + "\" is the name of a built-in preset. Please choose another name.", "Save Preset", wxOK | wxICON_INFORMATION, this);
            return;
        }
    const std::string utf8_name = name.ToUTF8().data();
    const std::string file_name = tv_preset_file_name(utf8_name);
    const wxString lower_file = wxString::FromUTF8(file_name.c_str()).Lower();
    for (const TvPreset& p : user_) {
        const std::string existing = std::filesystem::u8path(p.path).filename().u8string();
        if (wxString::FromUTF8(existing.c_str()).Lower() == lower_file) {
            if (wxMessageBox("Replace the preset \"" + name + "\"?", "Save Preset", wxYES_NO | wxICON_QUESTION, this) != wxYES) return;
            break;
        }
    }
    std::string error;
    if (!save_tv_preset(utf8_name, view_, &error)) {
        wxMessageBox(wxString::FromUTF8(error.c_str()), "Save Preset", wxOK | wxICON_ERROR, this);
        return;
    }
    reload_presets();
    int selection = 0;
    for (size_t p = 0; p < user_.size(); ++p) {
        const std::string existing = std::filesystem::u8path(user_[p].path).filename().u8string();
        if (wxString::FromUTF8(existing.c_str()).Lower() == lower_file) selection = 1 + GlView::tv_preset_count + int(p);
    }
    preset_->SetSelection(selection);
    update_buttons();
}

void TvDialog::delete_selected() {
    const int selected = user_index();
    if (selected < 0) return;
    const TvPreset preset = user_[selected];
    if (wxMessageBox("Delete the preset \"" + wxString::FromUTF8(preset.name.c_str()) + "\"?", "Delete Preset", wxYES_NO | wxICON_QUESTION, this) != wxYES) return;
    if (!delete_tv_preset(preset))
        wxMessageBox("Cannot delete " + wxString::FromUTF8(preset.path.c_str()), "Delete Preset", wxOK | wxICON_ERROR, this);
    reload_presets();
    preset_->SetSelection(0);       // the slider values stay as they are
    update_buttons();
}

}
