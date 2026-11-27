// MainFrame: the dialogs the window opens (TV settings, About, Keyboard, joystick keys, Open).
#include "main_frame.h"
#include "key_input.h"
#include "keyboard_dialog.h"
#include "ui.h"
#include <wx/config.h>
#include <wx/display.h>
#include <wx/filedlg.h>
#include <algorithm>

namespace frontend {

// Settings > TV Settings: modeless, the emulator keeps running (no begin_modal). Each change is saved at once.
void MainFrame::show_tv_dialog() {
    if (!tv_dialog_) {
        tv_dialog_ = new TvDialog(this, gl_, [this] { tv_settings_changed(); });
        // When it is shown or hidden the run state changes (see should_run).
        tv_dialog_->Bind(wxEVT_SHOW, &MainFrame::on_tv_dialog_show, this);
        // Beside the picture window when there is room, else over its right edge.
        const wxRect area = wxDisplay(wxDisplay::GetFromWindow(this)).GetClientArea();
        const wxSize size = tv_dialog_->GetSize();
        const int x = std::max(area.x, std::min(GetRect().GetRight() + 8, area.GetRight() - size.x));
        const int y = std::max(area.y, std::min(GetRect().y, area.GetBottom() - size.y));
        tv_dialog_->SetPosition(wxPoint(x, y));
    }
    tv_dialog_->sync();
    tv_dialog_->Show();
    tv_dialog_->Raise();
}

void MainFrame::tv_settings_changed() {
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        wxConfigBase::Get()->Write(wxString("tv_") + GlView::tv_knob(i).name, double(gl_.tv_value(i)));
    }
    wxConfigBase::Get()->Flush();
    if (canvas_) {
        canvas_->Refresh(false);
    }
}

void MainFrame::on_tv_dialog_show(wxShowEvent& e) {
    e.Skip();
    CallAfter([this] {
        if (!closing_ && !IsBeingDeleted()) {
            worker_.post({Action::Active, should_run(IsActive(), IsIconized())});
        }
    });
}

void MainFrame::destroy_tv_dialog() {
    if (tv_dialog_) {
        tv_dialog_->Destroy();
        tv_dialog_ = nullptr;
    }
}

void MainFrame::show_about() {
    begin_modal();
    showAbout(this);
    end_modal();
}

// Settings > Keyboard: modal, so the emulator pauses and no key reaches the C64. The dialog edits a
// draft; OK sends it to the worker (which saves it in the ini), Cancel changes nothing.
void MainFrame::show_keyboard_dialog() {
    begin_modal();
    const JoystickKeyConfig& joy = state_.keys;
    KeyboardDialog dialog(this, state_.keyboard_mode, state_.key_bindings,
                          {joy.key_up, joy.key_down, joy.key_left, joy.key_right, joy.key_fire});
    // --smoke-test ends the dialog from outside and must leave the settings alone.
    if (dialog.ShowModal() == wxID_OK && !launch_.house_smoke) {
        Command c{Action::Keyboard, dialog.mode()};
        c.path = dialog.bindings();
        worker_.post(c);
    }
    end_modal();
}

// Settings > Joystick Keys > Custom: one field per direction and Fire; click a field and press a key.
void MainFrame::custom_keys() {
    begin_modal();
    wxDialog dialog(this, wxID_ANY, "Configure Joystick Keys");
    auto box = new wxBoxSizer(wxVERTICAL);
    box->Add(new wxStaticText(&dialog, wxID_ANY, "Click a field and press a key to assign it."), 0, wxALL, 12);
    JoystickKeyConfig keys = state_.keys;
    int* values[] = {&keys.key_up, &keys.key_down, &keys.key_left, &keys.key_right, &keys.key_fire};
    const char* labels[] = {"Up", "Down", "Left", "Right", "Fire"};
    for (int i = 0; i < 5; ++i) {
        auto row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(new wxStaticText(&dialog, wxID_ANY, labels[i]), 1, wxALL, 6);
        auto field = new wxTextCtrl(&dialog, wxID_ANY, wxString::FromUTF8(App_GetKeyName(*values[i])),
                                    wxDefaultPosition, wxSize(150, -1), wxTE_READONLY);
        int* value = values[i];
        field->Bind(wxEVT_KEY_DOWN, [field, value](wxKeyEvent& e) {
            int k = key_id(e);
            if (k) {
                *value = k;
                field->SetValue(wxString::FromUTF8(App_GetKeyName(k)));
            }
        });
        row->Add(field, 0, wxALL, 6);
        box->Add(row, 0, wxEXPAND);
    }
    box->Add(dialog.CreateButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxALIGN_RIGHT, 12);
    dialog.SetSizerAndFit(box);
    if (dialog.ShowModal() == wxID_OK) {
        Command c{Action::Custom};
        c.keys = keys;
        worker_.post(c);
    }
    end_modal();
}

// File > Open and the Open button: the worker decides from the file what it is.
void MainFrame::open_file() {
    begin_modal();
    wxFileDialog dialog(this, "Open C64 File", {}, {},
                        "C64 files (*.d64;*.g64;*.prg;*.p00;*.crt;*.bin)|*.d64;*.g64;*.prg;*.p00;*.crt;*.bin|"
                        "Disk images (*.d64;*.g64)|*.d64;*.g64|"
                        "Programs (*.prg;*.p00)|*.prg;*.p00|"
                        "Cartridges (*.crt;*.bin)|*.crt;*.bin|"
                        "All files|*",
                        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        Command c{Action::Open};
        c.path = dialog.GetPath().ToUTF8().data();
        worker_.post(c);
    }
    end_modal();
}

}
