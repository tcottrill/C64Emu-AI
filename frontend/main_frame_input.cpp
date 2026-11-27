// MainFrame: keyboard handling, mouse capture, focus/activation/pause logic, drag and drop
// and the Windows message hook.
#include "main_frame.h"
#include "host/keys.h"
#include "key_input.h"
#ifdef __WXMSW__
#include "host/input/padin.h"
#endif

namespace frontend {

void MainFrame::key(wxKeyEvent& e, bool down) {
    int k = key_id(e);
    const bool fresh_press = down && !e.IsAutoRepeat();
    if (e.AltDown() && (e.GetKeyCode() == '/' || e.GetKeyCode() == '?')) {
        if (fresh_press) {
            show_about();
        }
        return;
    }
    if (k == KEY_F10) {
        if (down) {
            release();
        }
        return;
    }
    if (k == KEY_F11) {
        if (fresh_press) {
            worker_.post({Action::Warp});
        }
        return;
    }
    if (k == KEY_ENTER && e.AltDown()) {
        if (fresh_press) {
            toggle_fullscreen();
        }
        return;
    }
    if (e.ControlDown() && !e.AltDown() && k == 'O') {
        // File > Open (Ctrl+O): not a C64 key
        if (fresh_press && !modal_ && !closing_) {
            open_file();
        }
        return;
    }
    if (!k || modal_ || closing_) {
        return;
    }
#ifdef __WXMSW__
    // With both Shift keys held, Windows reports only one key-up, for the
    // key released last. Release whichever Shift is physically up, or the
    // other one stays held in the C64 matrix until focus is lost.
    if (!down && (k == KEY_LSHIFT || k == KEY_RSHIFT)) {
        constexpr int key_is_down = 0x8000;      // GetKeyState: the high bit
        for (int shift : {KEY_LSHIFT, KEY_RSHIFT}) {
            if (held_.count(shift) && !(GetKeyState(shift) & key_is_down)) {
                held_.erase(shift);
                worker_.post({Action::Key, shift, 0});
            }
        }
        return;
    }
#endif
    if (down) {
        if (!held_.insert(k).second) {
            return;
        }
    } else {
        held_.erase(k);
    }
    worker_.post({Action::Key, k, down ? 1 : 0});
}

void MainFrame::update_mouse_clip() {
#ifdef __WXMSW__
    if (captured_ && canvas_) {
        const auto p = canvas_->ClientToScreen(wxPoint(0, 0));
        const auto s = canvas_->GetClientSize();
        RECT r{p.x, p.y, p.x + s.x, p.y + s.y};
        ClipCursor(&r);
    }
#endif
}

void MainFrame::capture_mouse() {
    canvas_->SetFocus();
    captured_ = true;
#ifndef __WXMSW__
    if (!canvas_->HasCapture()) {
        canvas_->CaptureMouse();
    }
#endif
    update_mouse_clip();
    canvas_->SetCursor(wxCursor(wxCURSOR_BLANK));
    SetTitle("Commodore 64 Emulator - Mouse Captured (F10 to release)");
}

// Gives the keyboard and the mouse back: no key stays held, the pointer is free.
void MainFrame::release() {
    held_.clear();
    worker_.post({Action::Release});
#ifdef __WXMSW__
    if (captured_) {
        ClipCursor(nullptr);
    }
#endif
    captured_ = false;
    if (canvas_->HasCapture()) {
        canvas_->ReleaseMouse();
    }
    canvas_->SetCursor(wxNullCursor);
    SetTitle("Commodore 64 Emulator");
}

// Capturing hides and confines the pointer (F10 releases it). It is an
// option, off by default: a click otherwise just gives the C64 the keyboard.
void MainFrame::on_canvas_click(wxMouseEvent&) {
    if (capture_on_click_ || !launch_.smoke_output.empty()) {
        capture_mouse();
    } else {
        canvas_->SetFocus();
    }
}

void MainFrame::on_kill_focus(wxFocusEvent& e) {
    e.Skip();
    if (!IsBeingDeleted()) {
        release();
    }
}

void MainFrame::on_activate(wxActivateEvent& e) {
    e.Skip();
    if (IsBeingDeleted()) {
        return;
    }
    release();
    if (launch_.smoke_output.empty()) {
        worker_.post({Action::Active, should_run(e.GetActive(), IsIconized())});
    }
}

void MainFrame::on_iconize(wxIconizeEvent& e) {
    e.Skip();
    if (IsBeingDeleted()) {
        return;
    }
    release();
    worker_.post({Action::Active, should_run(IsActive(), e.IsIconized())});
}

void MainFrame::on_menu_open(wxMenuEvent& e) {
    e.Skip();
    if (IsBeingDeleted()) {
        return;
    }
    release();
    worker_.post({Action::Active, 0});
}

void MainFrame::on_menu_close(wxMenuEvent& e) {
    e.Skip();
    if (IsBeingDeleted()) {
        return;
    }
    if (!modal_) {
        worker_.post({Action::Active, should_run(IsActive(), IsIconized())});
    }
}

// Dropping a file opens it, whatever it is (see the worker's Action::Open).
void MainFrame::dropped(wxDropFilesEvent& e) {
    if (closing_ || IsBeingDeleted() || modal_ || e.GetNumberOfFiles() < 1) {
        return;
    }
    Command c{Action::Open};
    c.path = e.GetFiles()[0].ToUTF8().data();
    worker_.post(c);
    canvas_->SetFocus();
}

void MainFrame::set_manual_pause(bool paused) {
    manual_pause_ = paused;
    GetMenuBar()->Check(Pause, paused);
    pause_button_->SetLabel(paused ? "Resume" : "Pause");
    worker_.post({Action::Pause, paused});
}

void MainFrame::begin_modal() {
    ++modal_;
    release();
    worker_.post({Action::Active, 0});
}

void MainFrame::end_modal() {
    if (--modal_ > 0) {
        return;
    }
    worker_.post({Action::Active, should_run(IsActive(), IsIconized())});
    canvas_->SetFocus();
}

// Whether the emulation runs: never under a dialog; otherwise only in the
// active, visible window, unless "Pause When Inactive" is switched off.
bool MainFrame::should_run(bool active, bool iconized) const {
    if (modal_) {
        return false;
    }
    // The TV settings are used while watching the picture: losing activation to them is not inactivity.
    if (tv_dialog_ && tv_dialog_->IsShown() && !iconized) {
        return true;
    }
    return !pause_inactive_ || (active && !iconized);
}

#ifdef __WXMSW__
WXLRESULT MainFrame::MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) {
    if (message == WM_SYSCOMMAND) {
        auto command = wParam & 0xfff0;
        if (command == SC_KEYMENU && lParam == 0) {
            return 0;
        }
        if ((command == SC_SCREENSAVE || command == SC_MONITORPOWER) && !closing_ && !IsIconized()) {
            return 0;
        }
    }
    if (message == WM_DEVICECHANGE) {
        padin::device_change();   // a pad may have been plugged in: look at once
    }
    if ((message == WM_SYSKEYDOWN || message == WM_KEYDOWN) && wParam == VK_F10 && canvas_) {
        release();
        return 0;
    }
    if (message == WM_DISPLAYCHANGE && monitor_menu_) {
        CallAfter([this] { monitors_changed(); });
    }
    return wxFrame::MSWWindowProc(message, wParam, lParam);
}
#endif

}
