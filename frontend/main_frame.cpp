// MainFrame: construction, shutdown and the 16 ms tick. The rest of the class is in the
// main_frame_*.cpp files (see main_frame.h).
#include "main_frame.h"
#include "ui.h"
#include "iniFile.h"

namespace frontend {

MainFrame::MainFrame(const LaunchOptions& launch, int& exit_code)
    : wxFrame(nullptr, wxID_ANY, "Commodore 64 Emulator"),
      launch_(launch),
      exit_code_(exit_code) {
    SetIcons(appIcons());
    load_window_settings();
    // The About box's theme choice goes to [Display] Theme.
    setThemeSaver([this](const wxString& theme) { save_setting("Display", "Theme", theme.ToStdString()); });
    build_menu_bar();
    build_button_row();
    create_canvas();
    bar_->Show(show_toolbar_);   // before the first size and the first show: no flash, no wrong size
    auto sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(bar_, 0, wxEXPAND);
    sizer->Add(canvas_, 1, wxEXPAND);
    SetSizer(sizer);
    size_window(launch_.initial_scale, launch_.initial_pal);
#ifdef __WXMSW__
    center_on(selected_monitor_);
#else
    Centre();
#endif
    bind_events();
    // The worker announces each finished frame, so presentation follows the
    // emulation clock. The timer only drives menus, status and dialogs.
    worker_.on_frame = [this] {
        if (!present_pending_.exchange(true)) {
            CallAfter([this] {
                present_pending_ = false;
                present();
            });
        }
    };
    worker_.start(launch_.worker);
    timer_.Start(16);
    Show();
    canvas_->SetFocus();
    if (launch_.tv_dialog_at_start) {
        CallAfter([this] {
            if (!closing_) {
                show_tv_dialog();
            }
        });
    }
    if (launch_.house_smoke) {
        start_house_smoke();
    }
}

MainFrame::~MainFrame() {
    worker_.post({Action::Stop});
    worker_.join();
}

// Window behaviour and the TV settings, read before the first paint.
void MainFrame::load_window_settings() {
    // [Display] ShowToolbar was read with the other start-up settings (prepare_launch);
    // --hide-toolbar hides the row for this run only.
    show_toolbar_ = launch_.show_toolbar && !launch_.hide_toolbar;
    // [Display] PauseWhenInactive and CaptureMouseOnClick, read with them.
    pause_inactive_ = launch_.pause_inactive;
    capture_on_click_ = launch_.capture_on_click;
    // Screen type and TV knobs from c64Emu.ini; the worker has not started yet, so this thread
    // may still read the file directly.
    const std::string saved = get_config_string(std::string("Display"), std::string("ScreenType"), std::string("smooth"));
    filter_ = 0;
    for (int i = 0; i < 4; ++i) {
        if (saved == filter_names_[i]) {
            filter_ = i;
        }
    }
    if (launch_.screen_type_override >= 0) {
        filter_ = launch_.screen_type_override;
    }
    // The TV screen type's settings, one [TV] value per knob, read before the first paint.
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const auto& knob = GlView::tv_knob(i);
        gl_.set_tv_value(i, get_config_float("TV", knob.name, knob.initial));
    }
    if (launch_.tv_preset_override >= 0) {
        gl_.apply_tv_preset(launch_.tv_preset_override);
    }
    if (launch_.tv_user_preset) {
        for (int i = 0; i < GlView::tv_knob_count; ++i) {
            gl_.set_tv_value(i, launch_.tv_user_preset->values[i]);
        }
    }
}

void MainFrame::bind_events() {
    // Dropping a file opens it like File > Open. The canvas covers most of the window, so it takes drops too.
    DragAcceptFiles(true);
    canvas_->DragAcceptFiles(true);
    Bind(wxEVT_DROP_FILES, &MainFrame::dropped, this);
    canvas_->Bind(wxEVT_DROP_FILES, &MainFrame::dropped, this);
    canvas_->Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, &MainFrame::on_size, this);
    canvas_->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        update_mouse_clip();
        canvas_->Refresh(false);
        e.Skip();
    });
    for (auto event : {wxEVT_LEFT_DOWN, wxEVT_RIGHT_DOWN, wxEVT_MIDDLE_DOWN, wxEVT_AUX1_DOWN, wxEVT_AUX2_DOWN}) {
        canvas_->Bind(event, &MainFrame::on_canvas_click, this);
    }
    canvas_->Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { release(); });
    Bind(wxEVT_MOVE, [this](wxMoveEvent& e) {
        update_mouse_clip();
        e.Skip();
    });
    canvas_->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) { key(e, true); });
    canvas_->Bind(wxEVT_KEY_UP, [this](wxKeyEvent& e) { key(e, false); });
    canvas_->Bind(wxEVT_KILL_FOCUS, &MainFrame::on_kill_focus, this);
    Bind(wxEVT_ACTIVATE, &MainFrame::on_activate, this);
    Bind(wxEVT_ICONIZE, &MainFrame::on_iconize, this);
    Bind(wxEVT_MENU_OPEN, &MainFrame::on_menu_open, this);
    Bind(wxEVT_MENU_CLOSE, &MainFrame::on_menu_close, this);
    Bind(wxEVT_MENU, &MainFrame::on_command, this);
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::on_close, this);
    Bind(wxEVT_TIMER, &MainFrame::tick, this);
}

void MainFrame::on_close(wxCloseEvent& event) {
    if (state_.done) {
        worker_.join();
        release_gl();
        destroy_tv_dialog();
        Destroy();
        return;
    }
    closing_ = true;
    release();
    worker_.post({Action::Stop});
    if (event.CanVeto()) {
        event.Veto();
    }
}

void MainFrame::present() {
    if (closing_ || state_.done) {
        return;
    }
    auto latest = worker_.snapshot();
    if (latest.done) {
        return;              // tick() owns shutdown handling
    }
    state_ = std::move(latest);
    // A frame can be presented between two ticks: do not lose a flash that only this snapshot has.
    drive_led_seen_ = drive_led_seen_ || state_.drive_led;
    canvas_->Refresh(false);
}

void MainFrame::show_error_box(const std::string& text) {
    begin_modal();
    wxMessageBox(wxString::FromUTF8(text), "C64 Emulator", wxOK | wxICON_ERROR, this);
    end_modal();
}

void MainFrame::show_notice_box(const std::string& text) {
    begin_modal();
    wxMessageBox(wxString::FromUTF8(text), "C64 Emulator", wxOK | wxICON_INFORMATION, this);
    end_modal();
}

void MainFrame::tick(wxTimerEvent&) {
    state_ = worker_.snapshot();
    drive_led_seen_ = drive_led_seen_ || state_.drive_led;
    // The timer keeps firing inside a modal dialog's event loop. Shutdown
    // waits for the dialog to close: destroying the frame under it is not safe.
    if (state_.done && modal_) {
        return;
    }
    if (state_.done) {
        worker_.join();
        timer_.Stop();
        if (!state_.error.empty() && !closing_) {
            wxMessageBox(wxString::FromUTF8(state_.error), "Error", wxOK | wxICON_ERROR, this);
        }
        release_gl();
        destroy_tv_dialog();
        Destroy();
        return;
    }
    if (closing_) {
        return;
    }
    if (!state_.ready) {
        return;
    }
    if (restore_size_ticks_ > 0 && --restore_size_ticks_ == 0 && !IsFullScreen()) {
        size_window(state_.scale, state_.pal);
    }
    if (scale_ != state_.scale || sized_pal_ != state_.pal) {
        scale_ = state_.scale;
        sized_pal_ = state_.pal;
        if (!IsFullScreen()) {
            size_window(scale_, sized_pal_);
        }
    }
    auto bar = GetMenuBar();
    bar->Check(state_.pal ? Pal : Ntsc, true);
    bar->Check(state_.lle ? Lle : Hle, true);
    bar->Enable(Lle, state_.lle_available);
    bar->Check(Scale1 + state_.scale - 1, true);
    bar->Check(state_.port == 1 ? Port1 : Port2, true);
    bar->Check(Arrows + state_.scheme, true);
    const bool tape_in = (state_.tape & 1) != 0, tape_play = (state_.tape & 2) != 0;
    bar->Enable(TapePlay, tape_in && !(state_.tape & 4));
    bar->Check(TapePlay, tape_play);
    bar->Enable(TapeStop, tape_play);
    bar->Enable(TapeRewind, tape_in);
    bar->Enable(TapeEject, tape_in);
    const char* run_state = state_.warp ? "Warp" : "Running";
    if (state_.paused) {
        run_state = manual_pause_ ? "Paused" : "Paused (inactive)";
    }
    // The datasette's state, only while a tape is attached.
    const char* tape_state = !tape_in              ? ""
                             : (state_.tape & 4)   ? " | Tape: end"
                             : !tape_play          ? " | Tape: stopped"
                             : (state_.tape & 8)   ? " | Tape: playing"
                                                   : " | Tape: play (motor off)";
    SetStatusText(wxString::Format("%s | %s | %s%s | %llu frames", state_.pal ? "PAL" : "NTSC",
                                   state_.lle ? "1541" : "HLE", run_state, tape_state,
                                   static_cast<unsigned long long>(state_.frames)));
    update_drive_light();    // also while a dialog is open: the timer keeps running
    canvas_->Refresh(false);
    // One dialog at a time: a nested tick must not open another message
    // box, or re-enter the smoke sequence, while a dialog is up.
    if (modal_) {
        return;
    }
    if (!launch_.smoke_output.empty()) {
        smoke();
        return;
    }
    // --keyboard-dialog: open it once, as soon as the worker has published the keyboard settings.
    if (launch_.house_smoke && launch_.keyboard_dialog_at_start && !smoke_keyboard_opened_) {
        smoke_keyboard_opened_ = true;
        CallAfter([this] {
            if (!closing_ && !IsBeingDeleted()) {
                show_keyboard_dialog();
            }
        });
    }
    if (launch_.house_smoke) {
        return;              // runs without ROMs: no error boxes
    }
    if (!state_.error.empty() && shown_error_ != state_.error_revision) {
        shown_error_ = state_.error_revision;
        show_error_box(state_.error);
    }
    if (!state_.notice.empty() && shown_notice_ != state_.notice_revision) {
        shown_notice_ = state_.notice_revision;
        show_notice_box(state_.notice);
    }
}

}
