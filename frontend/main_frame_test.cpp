// MainFrame: the two test harnesses, kept apart from the production code.
//   --smoke PREFIX   a scripted run against real ROMs that writes PREFIX.txt (PASS/FAIL) and PREFIX.png
//   --smoke-test     the house smoke: the real window with a synthetic picture, optionally a dialog
//                    open, optionally saved to a PNG, then exit (CTest and the package builds)
#include "main_frame.h"
#include "host/keys.h"
#include "key_input.h"
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/dialog.h>
#include <filesystem>
#include <fstream>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace frontend {

namespace {

// The --smoke run gives up after this many ticks (16 ms each) in one stage.
constexpr int smoke_timeout_ticks = 3600;
// A booted machine has run at least this many frames.
constexpr uint64_t smoke_boot_frames = 240;
// How long --smoke-test waits before capturing when --smoke-ms is not given.
constexpr int house_smoke_default_ms = 700;
constexpr int house_smoke_screenshot_ms = 1500;

// Saves what a window draws as a PNG (smoke tests), as FreeSnip's saveWindow.
void save_window(wxTopLevelWindow* window, const wxString& path) {
#ifdef __WXGTK__
    // Rendering the widget tree also works on Wayland, where the screen cannot be read back.
    GtkWidget* widget = window->GetHandle();
    const int w = gtk_widget_get_allocated_width(widget);
    const int h = gtk_widget_get_allocated_height(widget);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surface);
    gtk_widget_draw(widget, cr);
    cairo_destroy(cr);
    cairo_surface_write_to_png(surface, path.utf8_str());
    cairo_surface_destroy(surface);
#else
    window->Raise();
    window->Update();
    const wxRect area = window->GetScreenRect();
    wxBitmap bitmap(area.GetSize());
    {
        wxMemoryDC memory(bitmap);
        wxScreenDC screen;
        memory.Blit(0, 0, area.width, area.height, &screen, area.x, area.y);
    }
    bitmap.ConvertToImage().SaveFile(path, wxBITMAP_TYPE_PNG);
#endif
}

// A dialog the capture should show: any open dialog, but the modeless TV dialog only with --tv-dialog.
bool is_capture_target(const wxDialog* dialog, const TvDialog* tv_dialog, bool tv_dialog_wanted) {
    return dialog->IsShown() && (dialog != tv_dialog || tv_dialog_wanted);
}

}   // namespace

// --smoke-test: the window is up with the synthetic picture; optionally open
// About, optionally save the top window as a PNG, then close everything.
void MainFrame::start_house_smoke() {
    if (launch_.smoke_about) {
        CallAfter([this] { show_about(); });
    }
    smoke_timer_.Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        wxTopLevelWindow* target = this;
        wxDialog* dialog = nullptr;
        // A modal dialog (About) is what the capture shows; the modeless TV dialog only with --tv-dialog.
        for (auto* window : wxTopLevelWindows) {
            auto* d = wxDynamicCast(window, wxDialog);
            if (d && is_capture_target(d, tv_dialog_, launch_.tv_dialog_at_start)) {
                target = d;
                if (d != tv_dialog_) {
                    dialog = d;
                }
            }
        }
        if (!launch_.smoke_screenshot.empty()) {
            save_window(target, launch_.smoke_screenshot);
        }
        if (dialog) {
            dialog->EndModal(wxID_OK);
        }
        Close();
    });
    int delay_ms = house_smoke_default_ms;
    if (launch_.smoke_delay_ms > 0) {
        delay_ms = launch_.smoke_delay_ms;
    } else if (!launch_.smoke_screenshot.empty()) {
        delay_ms = house_smoke_screenshot_ms;
    }
    smoke_timer_.StartOnce(delay_ms);
}

// Checks that the key translation, the mouse capture and the monitor choice behave: sets parity_ok_.
void MainFrame::smoke_check_input() {
    wxKeyEvent key_event(wxEVT_KEY_DOWN);
    key_event.m_keyCode = WXK_NUMPAD_DELETE;
    parity_ok_ &= key_id(key_event) == KEY_NUMPAD_DECIMAL;
    key_event.m_keyCode = WXK_ALT;
    key_event.m_rawFlags = 0x01000000;      // the extended-key flag: right-hand Alt on Windows
    key_event.m_rawCode = 0xffea;           // X11 Alt_R
    parity_ok_ &= key_id(key_event) == VK_RMENU;
#ifdef __WXMSW__
    parity_ok_ &= monsel::FromWindow((HWND)GetHandle()).handle == selected_monitor_.handle;
    wxMouseEvent click(wxEVT_RIGHT_DOWN);
    canvas_->GetEventHandler()->ProcessEvent(click);
    RECT clip{};
    GetClipCursor(&clip);
    auto origin = canvas_->ClientToScreen(wxPoint(0, 0));
    parity_ok_ &= captured_ && GetTitle().Contains("F10 to release") && clip.left == origin.x && clip.top == origin.y;
    SendMessageW((HWND)canvas_->GetHandle(), WM_SYSKEYDOWN, VK_F10, 0);
    parity_ok_ &= !captured_ && !GetTitle().Contains("Captured");
    release();
#endif
}

// Writes PREFIX.txt (and PREFIX.png) once the last stage has run.
void MainFrame::smoke_report() {
    Layout();
    const wxSize expected = picture_size(2, state_.pal);
    bool ok = parity_ok_ && toolbar_ok_ && state_.frames == paused_frames_ && state_.loaded && state_.frame && state_.error.empty()
              // The canvas is exactly the picture: the window follows the picture width and the button
              // row wraps to it, also after fullscreen.
              && !IsFullScreen() && canvas_->GetClientSize() == expected;
    if (state_.frame) {
        ok = image_of(*state_.frame, state_.pal).SaveFile(wxString::FromUTF8(launch_.smoke_output + ".png"),
                                                          wxBITMAP_TYPE_PNG) && ok;
    }
    std::ofstream report(std::filesystem::u8path(launch_.smoke_output + ".txt"));
    report << (ok ? "PASS" : "FAIL") << " frames=" << state_.frames << " paused_resize_fullscreen=1 parity="
           << parity_ok_ << " toolbar=" << toolbar_ok_ << " canvas=" << canvas_->GetClientSize().x << "x" << canvas_->GetClientSize().y << "\n";
    exit_code_ = ok ? 0 : 1;
    Close();
    Close();
    smoke_stage_ = 7;
}

// --smoke PREFIX: one step per tick. Stages: 0 wait for boot and check input, 1 wait for the
// pause, 2 resized and fullscreen, 3 back to a window, 4 Show Toolbar off, 5 and on again, 6 back to the
// start state, then report.
void MainFrame::smoke() {
    ++smoke_ticks_;
    if (smoke_ticks_ > smoke_timeout_ticks) {
        std::ofstream report(std::filesystem::u8path(launch_.smoke_output + ".txt"));
        report << "FAIL timeout frames=" << state_.frames << " ready=" << state_.basic_ready
               << " error=" << state_.error << "\n";
        exit_code_ = 2;
        Close();
        return;
    }
    // Booted: BASIC waits at READY., or a startup program has taken over. The
    // worker loads a startup program only after BASIC was ready, and a running
    // program is exactly when the READY. prompt is no longer current.
    if (smoke_stage_ == 0 && state_.frames >= smoke_boot_frames &&
        (state_.basic_ready || !launch_.worker.startup.empty())) {
        smoke_check_input();
        // Exercise a real nested wx dialog loop; Cancel must not apply keys.
        const auto before = state_.keys;
        CallAfter([] {
            for (auto window : wxTopLevelWindows) {
                if (auto dialog = wxDynamicCast(window, wxDialog)) {
                    if (dialog->IsModal()) {
                        dialog->EndModal(wxID_CANCEL);
                    }
                }
            }
        });
        custom_keys();
        if (state_.keys.key_up != before.key_up) {
            exit_code_ = 3;
            Close();
            return;
        }
        worker_.post({Action::Pause, 1});
        smoke_stage_ = 1;
        smoke_ticks_ = 0;
    } else if (smoke_stage_ == 1 && state_.paused) {
        paused_frames_ = state_.frames;
        SetSize(850, 640);
        toggle_fullscreen();
        worker_.post({Action::Scale, 2});
        smoke_stage_ = 2;
        smoke_ticks_ = 0;
    } else if (smoke_stage_ == 2 && smoke_ticks_ > 20) {
        toggle_fullscreen();
        smoke_stage_ = 3;
        smoke_ticks_ = 0;
    } else if (smoke_stage_ == 3 && smoke_ticks_ > 20) {
        smoke_toolbar_start_ = show_toolbar_;
        smoke_set_toolbar(false);
        smoke_stage_ = 4;
        smoke_ticks_ = 0;
    } else if (smoke_stage_ == 4 && smoke_ticks_ > 10) {
        smoke_check_toolbar(false);
        smoke_set_toolbar(true);
        smoke_stage_ = 5;
        smoke_ticks_ = 0;
    } else if (smoke_stage_ == 5 && smoke_ticks_ > 10) {
        smoke_check_toolbar(true);
        // Back to how the run started; a start with --hide-toolbar must not save anything.
        if (!smoke_toolbar_start_) {
            set_toolbar(false, !launch_.hide_toolbar);
        }
        smoke_stage_ = 6;
        smoke_ticks_ = 0;
    } else if (smoke_stage_ == 6 && smoke_ticks_ > 10) {
        smoke_report();
    }
}

// Settings > Show Toolbar chosen from the menu: the same menu event the item sends. A run started
// with --hide-toolbar must leave the ini alone, so it calls the same function without the save.
void MainFrame::smoke_set_toolbar(bool show) {
    if (launch_.hide_toolbar) {
        set_toolbar(show, false);
        return;
    }
    wxCommandEvent event(wxEVT_MENU, ShowToolbar);
    event.SetInt(show ? 1 : 0);
    event.SetEventObject(this);
    ProcessWindowEvent(event);
}

// The window is the picture, plus the row's height only while the row is shown.
void MainFrame::smoke_check_toolbar(bool shown) {
    const wxSize picture = picture_size(2, state_.pal);
    const int row = shown ? bar_->GetSize().y : 0;
    const wxSize client = GetClientSize();
    toolbar_ok_ &= bar_->IsShown() == shown && show_toolbar_ == shown && (!shown || row > 0) &&
                   client.x == picture.x && client.y == picture.y + row && canvas_->GetClientSize() == picture;
}

}
