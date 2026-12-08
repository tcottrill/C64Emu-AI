// MainFrame: the menu bar, the button row, the menu and button commands, and the
// Windows startup-monitor menu.
#include "main_frame.h"
#include "ui.h"
#include <wx/dirdlg.h>
#include <wx/filedlg.h>

namespace frontend {

wxMenu* MainFrame::build_file_menu() {
    auto file = new wxMenu;
    file->Append(Open, "&Open...\tCtrl+O");
    file->AppendSeparator();
    file->Append(Cart, "Load &Cart...");
    file->Append(Eject, "&Eject Cart");
    file->Append(Prg, "Load &PRG...");
    file->Append(Disk, "Load &Disk...");
    file->Append(Tape, "Load &Tape...");
    // The datasette's keys. Play is a check item: it shows whether PLAY is down.
    auto tape = new wxMenu;
    tape->AppendCheckItem(TapePlay, "&Play");
    tape->Append(TapeStop, "&Stop");
    tape->Append(TapeRewind, "&Rewind");
    tape->Append(TapeEject, "&Eject");
    file->AppendSubMenu(tape, "T&ape");
    file->AppendSeparator();
    file->Append(RomDir, "Set R&OM Folder...");
    file->AppendSeparator();
    file->Append(Reset, "&Reset");
    file->AppendCheckItem(Pause, "&Pause");
    file->Append(Shot, "Save &Screenshot...");
    file->AppendSeparator();
    file->Append(wxID_EXIT, "E&xit");
    return file;
}

wxMenu* MainFrame::build_settings_menu() {
    auto settings = new wxMenu;
    settings->AppendRadioItem(Ntsc, "&NTSC Video");
    settings->AppendRadioItem(Pal, "&PAL Video");
    auto drive = new wxMenu;
    drive->AppendRadioItem(Lle, "&Low-level (1541)");
    drive->AppendRadioItem(Hle, "&High-level (HLE)");
    settings->AppendSubMenu(drive, "&Drive");
    auto scale = new wxMenu;
    for (int i = 0; i < 4; ++i) {
        scale->AppendRadioItem(Scale1 + i, wxString::Format("%dx", i + 1));
    }
    settings->AppendSubMenu(scale, "&Scale");
    auto port = new wxMenu;
    port->AppendRadioItem(Port1, "Port &1");
    port->AppendRadioItem(Port2, "Port &2");
    settings->AppendSubMenu(port, "Joystick &Port");
    auto keys = new wxMenu;
    keys->AppendRadioItem(Arrows, "&Arrows + RCtrl");
    keys->AppendRadioItem(Wasd, "&WASD + Space");
    keys->AppendRadioItem(Numpad, "&Numpad");
    keys->AppendRadioItem(Custom, "&Custom...");
    settings->AppendSubMenu(keys, "Joystick &Keys");
    settings->Append(KeyboardSettings, "&Keyboard...");
    settings->Append(Fullscreen, "Toggle &Fullscreen\tAlt+Enter");
    settings->Append(Warp, "Toggle &Warp\tF11");
    auto filter = new wxMenu;
    filter->AppendRadioItem(FilterSmooth, "S&mooth");
    filter->AppendRadioItem(FilterSharp, "&Sharp (hard pixel edges)");
    filter->AppendRadioItem(FilterCrisp, "&Crisp (whole-number enlargement, then smoothed)");
    filter->AppendRadioItem(FilterTv, "&TV (composite: soft, with colour fringing)");
    filter->Check(FilterSmooth + filter_, true);
    settings->AppendSubMenu(filter, "Scree&n Type");
    settings->Append(TvSettings, "&TV Settings...");
    settings->AppendSeparator();
    settings->AppendCheckItem(PauseInactive, "Pause When &Inactive")->Check(pause_inactive_);
    settings->AppendCheckItem(CaptureClick, "&Capture Mouse on Click (F10 releases)")->Check(capture_on_click_);
    // No accelerator: every plain key and most Ctrl and Alt combinations belong to the C64 keyboard.
    settings->AppendCheckItem(ShowToolbar, "Show Tool&bar")->Check(show_toolbar_);
#ifdef __WXMSW__
    monitor_menu_ = new wxMenu;
    settings->AppendSubMenu(monitor_menu_, "Startup &Monitor");
    selected_monitor_ = monsel::Select(launch_.starting_monitor, launch_.starting_monitor_id);
    refresh_monitors();
#endif
    return settings;
}

void MainFrame::build_menu_bar() {
    auto bar = new wxMenuBar;
    bar->Append(build_file_menu(), "&File");
    bar->Append(build_settings_menu(), "&Settings");
    auto help = new wxMenu;
    help->Append(Kofi, "&Support me on Ko-fi");   // the button row's cup, for when the row is hidden
    help->Append(wxID_ABOUT, "&About...");
    bar->Append(help, "&Help");
    SetMenuBar(bar);
    wxAcceleratorEntry shortcuts[4];
    shortcuts[0].Set(wxACCEL_ALT, '/', wxID_ABOUT);
    shortcuts[1].Set(wxACCEL_ALT | wxACCEL_SHIFT, '/', wxID_ABOUT);
    shortcuts[2].Set(wxACCEL_ALT, WXK_RETURN, Fullscreen);
    shortcuts[3].Set(wxACCEL_NORMAL, WXK_F11, Warp);
    SetAcceleratorTable(wxAcceleratorTable(4, shortcuts));
    build_status_bar();
}

// Two fields: the text (it takes what is left) and the drive light at the right end.
void MainFrame::build_status_bar() {
    CreateStatusBar(2);
    drive_light_ = new DriveLight(GetStatusBar());
    const int widths[2] = {-1, drive_light_->GetBestSize().x};
    SetStatusWidths(2, widths);
    // A control in a status bar follows its field: place it again whenever the bar is resized.
    GetStatusBar()->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        place_drive_light();
        event.Skip();
    });
    place_drive_light();
}

void MainFrame::place_drive_light() {
    wxRect field;
    if (drive_light_ && GetStatusBar()->GetFieldRect(1, field)) {
        drive_light_->SetSize(field);
    }
}

// House layout: one row of plain native buttons for the everyday actions, with the Ko-fi cup and
// About at the far right. The menu bar keeps the settings. The row wraps onto further lines when
// the window (as wide as the picture) is narrower than the buttons; size_window sets its height.
void MainFrame::build_button_row() {
    const int gap = FromDIP(3);          // each item has this on every side: 6 DIP between neighbours
    bar_ = new wxPanel(this);
    row_ = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    auto add = [&](wxWindow* parent, wxSizer* to, const wxString& label, int id) {
        auto button = new wxButton(parent, id, label);
        to->Add(button, 0, wxALL | wxALIGN_CENTER_VERTICAL, gap);
        return button;
    };
    add(bar_, row_, "Open...", Open);
    add(bar_, row_, "Reset", Reset);
    pause_button_ = add(bar_, row_, "Pause", Pause);
    add(bar_, row_, "Screenshot...", Shot);
    add(bar_, row_, "Quit", wxID_EXIT);
    // A wrap sizer has no stretch spacer. The cup and About live in one panel at the end of the row,
    // and bar_height_for widens that panel to fill the line, so they sit at its right edge.
    tail_ = new wxPanel(bar_);
    auto tail_box = new wxBoxSizer(wxHORIZONTAL);
    tail_box->AddStretchSpacer();
    tail_box->Add(makeKofiButton(tail_, true), 0, wxALL | wxALIGN_CENTER_VERTICAL, gap);
    add(tail_, tail_box, "About", wxID_ABOUT);
    tail_->SetSizer(tail_box);
    row_->Add(tail_, 0, wxALL | wxALIGN_CENTER_VERTICAL, gap);
    auto bar_box = new wxBoxSizer(wxVERTICAL);
    bar_box->Add(row_, 0, wxALL | wxEXPAND, gap);
    bar_->SetSizer(bar_box);
    bar_->Bind(wxEVT_BUTTON, &MainFrame::on_button, this);
}

// A button click is the same command as its menu item. The keyboard goes back
// to the C64 afterwards: a focused button would swallow Space and Return.
void MainFrame::on_button(wxCommandEvent& event) {
    if (event.GetId() == Pause) {
        set_manual_pause(!manual_pause_);
    } else {
        on_command(event);
    }
    if (!closing_ && !IsBeingDeleted()) {
        canvas_->SetFocus();
    }
}

void MainFrame::on_command(wxCommandEvent& event) {
    int id = event.GetId();
    if (closing_) {
        return;
    }
    if (id == Open) {
        open_file();
        return;
    }
    if (id == wxID_EXIT) {
        Close();
        return;
    }
    if (id == Fullscreen) {
        toggle_fullscreen();
        return;
    }
    if (id == wxID_ABOUT) {
        show_about();
        return;
    }
    if (id == Kofi) {
        openKofiPage();
        return;
    }
    if (id == ShowToolbar) {
        set_toolbar(event.IsChecked());
        return;
    }
#ifdef __WXMSW__
    auto monitor = monitor_items_.find(id);
    if (monitor != monitor_items_.end()) {
        select_monitor(monitor->second);
        return;
    }
#endif
    if (id == Custom) {
        custom_keys();
        return;
    }
    if (id == TvSettings) {
        show_tv_dialog();
        return;
    }
    if (id == KeyboardSettings) {
        show_keyboard_dialog();
        return;
    }
    if (id >= FilterSmooth && id <= FilterTv) {
        choose_screen_type(id);
        return;
    }
    if (id == PauseInactive || id == CaptureClick) {
        toggle_window_option(id, event.IsChecked());
        return;
    }
    if (id == RomDir) {
        choose_rom_folder();
        return;
    }
    if (id == Cart || id == Prg || id == Disk || id == Tape || id == Shot) {
        load_or_save_file(id);
        return;
    }
    if (id >= TapePlay && id <= TapeEject) {
        worker_.post({Action::TapeControl, id - TapePlay});
        return;
    }
    if (id >= Scale1 && id <= Scale4) {
        worker_.post({Action::Scale, id - Scale1 + 1});
        return;
    }
    if (id >= Arrows && id <= Numpad) {
        worker_.post({Action::Scheme, id - Arrows});
        return;
    }
    switch (id) {
    case Reset:
        worker_.post({Action::Reset});
        break;
    case Eject:
        worker_.post({Action::Eject});
        break;
    case Pause:
        set_manual_pause(event.IsChecked());
        break;
    case Pal:
    case Ntsc:
        worker_.post({Action::Pal, id == Pal});
        break;
    case Lle:
    case Hle:
        worker_.post({Action::Drive, id == Lle});
        break;
    case Port1:
    case Port2:
        worker_.post({Action::Port, id == Port1 ? 1 : 2});
        break;
    case Warp:
        worker_.post({Action::Warp});
        break;
    }
}

void MainFrame::choose_screen_type(int id) {
    filter_ = id - FilterSmooth;
    save_setting("Display", "ScreenType", filter_names_[filter_]);
    canvas_->Refresh(false);
}

void MainFrame::save_setting(const char* section, const char* key, std::string value) {
    Command c{Action::Setting};
    c.section = section;
    c.key = key;
    c.path = std::move(value);
    worker_.post(c);
}

// Settings > Pause When Inactive and Capture Mouse on Click, saved at once in the ini ([Display]).
void MainFrame::toggle_window_option(int id, bool checked) {
    if (id == PauseInactive) {
        pause_inactive_ = checked;
    } else {
        capture_on_click_ = checked;
    }
    worker_.post({id == PauseInactive ? Action::PauseInactive : Action::CaptureClick, checked ? 1 : 0});
    if (!capture_on_click_ && captured_) {
        release();
    }
}

// Settings > Show Toolbar: the window keeps the picture's exact size, so it shrinks or grows by the
// row's height. In fullscreen the row stays hidden; leaving fullscreen applies the setting.
void MainFrame::set_toolbar(bool show, bool save) {
    show_toolbar_ = show;
    GetMenuBar()->Check(ShowToolbar, show);
    if (save) {
        worker_.post({Action::Toolbar, show ? 1 : 0});
    }
    if (!IsFullScreen()) {
        bar_->Show(show);
        size_window(state_.scale, state_.pal);
    }
}

void MainFrame::choose_rom_folder() {
    begin_modal();
    wxDirDialog dialog(this, "Select the folder containing the C64 ROM files", wxString::FromUTF8(state_.roms),
                       wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        Command c{Action::Roms};
        c.path = dialog.GetPath().ToUTF8().data();
        worker_.post(c);
    }
    end_modal();
}

// File > Load Cart, Load PRG, Load Disk, Load Tape (each its own file filter) and Save Screenshot.
void MainFrame::load_or_save_file(int id) {
    begin_modal();
    const bool save = id == Shot;
    wxString filter;
    if (id == Cart) {
        filter = "Cartridges (*.crt;*.bin)|*.crt;*.bin|All files|*";
    } else if (id == Prg) {
        filter = "Programs (*.prg)|*.prg|All files|*";
    } else if (id == Disk) {
        filter = "Disk images (*.d64;*.g64)|*.d64;*.g64|All files|*";
    } else if (id == Tape) {
        filter = "Tape images (*.tap)|*.tap|All files|*";
    } else {
        filter = "PNG image (*.png)|*.png";
    }
    wxFileDialog dialog(this, save ? "Save Screenshot" : "Load C64 File", {}, {}, filter,
                        save ? wxFD_SAVE | wxFD_OVERWRITE_PROMPT : wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        if (save) {
            if (state_.frame && !savePng(image_of(*state_.frame, state_.pal), dialog.GetPath())) {
                wxMessageBox("Unable to save screenshot.", "Error", wxOK | wxICON_ERROR, this);
            }
        } else {
            Command c{id == Cart  ? Action::Cart
                      : id == Prg ? Action::Prg
                      : id == Tape ? Action::Tape
                                   : Action::Disk};
            c.path = dialog.GetPath().ToUTF8().data();
            worker_.post(c);
        }
    }
    end_modal();
}

#ifdef __WXMSW__
void MainFrame::center_on(const monsel::MonitorDesc& monitor) {
    RECT r = monsel::CenterInWorkArea(GetSize().x, GetSize().y, monitor);
    SetWindowPos((HWND)GetHandle(), nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Settings > Startup Monitor: one radio item per attached monitor, the selected one checked.
void MainFrame::refresh_monitors() {
    for (const auto& item : monitor_items_) {
        monitor_menu_->Destroy(item.first);
        wxWindow::UnreserveControlId(item.first);
    }
    monitor_items_.clear();
    for (const auto& monitor : monsel::Enumerate()) {
        int id = wxWindow::NewControlId();
        monitor_items_[id] = monitor;
        wxString label = wxString::Format("%d%s", monitor.number, monitor.primary ? " (primary)" : "");
        if (!monitor.friendlyName.empty()) {
            label += " - " + wxString::FromUTF8(monitor.friendlyName);
        }
        monitor_menu_->AppendRadioItem(id, label);
        if (monitor.handle == selected_monitor_.handle) {
            monitor_menu_->Check(id, true);
        }
    }
}

// A monitor was chosen in the menu: move the window there and save the choice.
void MainFrame::select_monitor(const monsel::MonitorDesc& monitor) {
    selected_monitor_ = monitor;
    launch_.starting_monitor = selected_monitor_.number;
    launch_.starting_monitor_id = selected_monitor_.deviceId;
    release();
    bool full = IsFullScreen();
    if (full) {
        toggle_fullscreen();
    }
    center_on(selected_monitor_);
    if (full) {
        toggle_fullscreen();
    }
    Command c{Action::Monitor, launch_.starting_monitor};
    c.path = launch_.starting_monitor_id;
    worker_.post(c);
}

// The display configuration changed (a monitor was plugged or removed).
void MainFrame::monitors_changed() {
    if (closing_) {
        return;
    }
    selected_monitor_ = monsel::Select(launch_.starting_monitor, launch_.starting_monitor_id);
    refresh_monitors();
    RECT r{};
    GetWindowRect((HWND)GetHandle(), &r);
    if (!monsel::IsRectVisible(r)) {
        if (IsFullScreen()) {
            ShowFullScreen(false);
        }
        center_on(monsel::Primary());
    }
    update_mouse_clip();
}
#endif

}
