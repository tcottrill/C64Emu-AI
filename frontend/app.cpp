// The wxApp: start-up (settings, command line, data folder, log), the main window, exit code.
#include "main_frame.h"    // first: it pulls in aae_gl.h, which must precede wx's GL headers
#include "launch_options.h"
#include "ui.h"
#include "sys_log.h"
#include <wx/config.h>
#include <wx/stdpaths.h>
#include <vector>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif
#ifdef __WXMSW__
#include <mmsystem.h>
#endif

using namespace frontend;

namespace {

class App final : public wxApp {
public:
    bool OnInit() override {
#ifdef __WXGTK__
        // The Wayland app_id / X11 class must match the .desktop file for the taskbar icon.
        g_set_prgname(appId);
#endif
        wxInitAllImageHandlers();
        SetAppName("C64Emu");
        SetVendorName("tcottrill");
        // Every setting, the theme included, lives in c64Emu.ini: the program is portable and
        // writes nothing to the registry. wxConfig is never created, not even on demand.
        wxConfigBase::DontCreateOnDemand();
        // Linux: settings go under ~/.local/share and ~/.config (XDG), not a dot folder in $HOME.
        wxStandardPaths::Get().SetFileLayout(wxStandardPaths::FileLayout_XDG);
        std::vector<wxString> args;
        for (int i = 0; i < argc; ++i) {
            args.push_back(argv[i]);
        }
        const ParseResult parsed = parse_command_line(args, launch_);
        if (parsed.status != ParseStatus::Run) {
            wxMessageBox(parsed.message, parsed.title, parsed.message_style);
            return false;
        }
        wxString error;
        if (!prepare_launch(launch_, &error)) {
            wxMessageBox(error, "C64 Emulator", wxOK | wxICON_ERROR);
            return false;
        }
        // The theme comes from the ini, so only now; still before the first window
        // (Windows applies it only then).
        setSavedTheme(wxString::FromUTF8(launch_.theme));
        SetAppearance(savedAppearance());
        LogOpen("c64Emu.log");
        if (!launch_.smoke_output.empty()) {
            Log::setLevel(Log::Level::Error);
        }
#ifdef __WXMSW__
        // Timers and thread waits otherwise run on the 15.6 ms system tick,
        // which cannot pace 50/60 Hz frames evenly.
        timeBeginPeriod(1);
#endif
        new MainFrame(launch_, result_code_);
        return true;
    }

    int OnRun() override {
        wxApp::OnRun();
        return result_code_;
    }

    int OnExit() override {
#ifdef __WXMSW__
        timeEndPeriod(1);
#endif
        LogClose();
        return 0;
    }

private:
    LaunchOptions launch_;
    int result_code_ = 0;
};

}

wxIMPLEMENT_APP(App);
