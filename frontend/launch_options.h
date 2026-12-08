// Everything the command line and the start-up settings decide, as one struct, and the two
// functions that fill it: parse_command_line (arguments only, no dialogs, no file access)
// and prepare_launch (paths, data folder, working directory, TV preset and ini settings).
// The caller shows the messages they return.
#pragma once
#include "tv_presets.h"      // first: it pulls in aae_gl.h, which must precede wx's GL headers
#include "worker.h"
#include <wx/string.h>
#include <optional>
#include <string>
#include <vector>

namespace frontend {

struct LaunchOptions {
    Options worker;                       // ROM folder, ini file, startup file, --cycle, --silent
    std::string data_folder;              // --data-dir (empty: decided by prepare_launch)

    // --smoke PREFIX: the scripted test run that writes PREFIX.txt and PREFIX.png.
    std::string smoke_output;

    // --smoke-test (house switch, used by CTest and the package builds): open the real
    // window with a synthetic picture, optionally the About box, optionally save what
    // the window draws to a PNG, then exit. No ROMs, no audio, no settings written.
    bool house_smoke = false;
    bool smoke_about = false;
    int smoke_delay_ms = 0;               // --smoke-ms N: how long --smoke-test waits before it captures and exits
    wxString smoke_screenshot;            // --screenshot PNG
    bool tv_dialog_at_start = false;      // --tv-dialog: open the TV settings at start
    bool keyboard_dialog_at_start = false;  // --keyboard-dialog: open Keyboard settings once the worker is ready
    int drive_light_track = -1;           // --drive-light N (with --smoke-test): show the light lit at track N

    // This run only, nothing saved.
    int screen_type_override = -1;        // --smooth / --sharp / --crisp / --tv: a ScreenType, or -1
    bool hide_toolbar = false;            // --hide-toolbar: start without the button row, the ini untouched
    int tv_preset_override = -1;          // --tv-preset N: a built-in TV preset, or -1
    std::string tv_user_preset_name;      // --tv-preset NAME: a user preset (tv-presets folder)
    std::optional<TvPreset> tv_user_preset;   // that preset, resolved by prepare_launch

    int initial_scale = 3;                // from the ini, [Display] Scale
    bool show_toolbar = true;             // from the ini, [Display] ShowToolbar
    bool pause_inactive = true;           // from the ini, [Display] PauseWhenInactive
    bool capture_on_click = false;        // from the ini, [Display] CaptureMouseOnClick
    std::string theme = "system";         // from the ini, [Display] Theme (system, light, dark)
    bool initial_pal = false;             // from the ini, [Video] Standard

#ifdef __WXMSW__
    int monitor_override = 0;             // --monitor N
    std::string monitor_id_override;      // --monitor-id ID
    int starting_monitor = 1;             // the override, else the ini's [main] starting_monitor
    std::string starting_monitor_id;
#endif
};

enum class ParseStatus {
    Run,        // start the program
    Help,       // show the message, then exit
    Error,      // show the message, then exit
};

struct ParseResult {
    ParseStatus status = ParseStatus::Run;
    wxString message;
    wxString title;
    long message_style = wxOK | wxCENTRE;   // wxMessageBox style for the message
};

// The folder holding the executable (the default place for roms and c64Emu.ini).
wxString executable_folder();

// args[0] is the program name. Fills the options the arguments decide.
ParseResult parse_command_line(const std::vector<wxString>& args, LaunchOptions& launch);

// Resolves paths, creates the data folder and makes it the working directory, loads the
// named TV preset, opens the ini and reads the start-up settings. Returns false with an
// error message when the program cannot start.
bool prepare_launch(LaunchOptions& launch, wxString* error);

}
