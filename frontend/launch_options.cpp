// Command-line parsing and the start-up settings (see launch_options.h).
#include "launch_options.h"
#include "gl_view.h"
#include "iniFile.h"
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/filefn.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>

namespace frontend {

namespace {

const char* const help_text =
    "c64emu [--rom-dir PATH] [--data-dir PATH] [--config FILE] [--cycle] [--silent] "
    "[--smooth | --sharp | --crisp | --tv] [--tv-preset N|NAME] [--tv-dialog] [--keyboard-dialog] [FILE]\n\n"
    "--tv-preset: TV look, for this run only: N is 0 Good monitor, 1 Family TV, 2 Worn out; "
    "NAME is a preset you saved in TV Settings (the tv-presets folder). "
    "--tv-dialog: open TV Settings at start.\n\n"
    "Testing: --smoke-test [--about] [--keyboard-dialog] [--drive-light N] [--hide-toolbar] [--screenshot PNG] "
    "[--smoke-ms N]\n"
    "--keyboard-dialog: with --smoke-test, open Settings > Keyboard and capture it.\n"
    "--drive-light N: with --smoke-test, show the drive light lit with track N.\n"
    "--hide-toolbar: start without the button row, for this run only (Settings > Show Toolbar is not saved).";

ParseResult failure(const wxString& message, const wxString& title, long style) {
    ParseResult result;
    result.status = ParseStatus::Error;
    result.message = message;
    result.title = title;
    result.message_style = style;
    return result;
}

ParseResult help_requested() {
    ParseResult result;
    result.status = ParseStatus::Help;
    result.message = help_text;
    result.title = "C64Emu";
    return result;
}

std::string absolute_utf8(const std::string& path) {
    return std::filesystem::absolute(std::filesystem::u8path(path)).u8string();
}

#ifdef __WXMSW__
// --monitor N. Returns an error message, or an empty string.
wxString read_monitor_number(const wxString& value, LaunchOptions& launch) {
    long number = 0;
    if (!value.ToLong(&number) || number < 1 || number > 32767) {
        return "Monitor must be a positive number.";
    }
    launch.monitor_override = int(number);
    launch.monitor_id_override.clear();
    return wxString();
}
#endif

// --tv-preset N|NAME. Returns an error message, or an empty string.
wxString read_tv_preset(const wxString& value, LaunchOptions& launch) {
    long n = -1;
    if (value.ToLong(&n)) {
        if (n < 0 || n >= GlView::tv_preset_count) {
            return wxString::Format(
                "--tv-preset takes a number from 0 to %d, or the name of a preset you saved.",
                GlView::tv_preset_count - 1);
        }
        launch.tv_preset_override = int(n);
    } else if (value.empty()) {
        return "--tv-preset needs a number from 0 to " + wxString::Format("%d", GlView::tv_preset_count - 1) +
               ", or the name of a preset you saved.";
    } else {
        launch.tv_user_preset_name = value.ToUTF8().data();
    }
    return wxString();
}

}   // namespace

wxString executable_folder() {
    return wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
}

ParseResult parse_command_line(const std::vector<wxString>& args, LaunchOptions& launch) {
    Options& worker = launch.worker;
    worker.roms = (executable_folder() + "/roms/").ToUTF8().data();
    const int argc = int(args.size());
    for (int i = 1; i < argc; ++i) {
        const wxString& arg = args[i];
        auto next = [&]() {
            return i + 1 < argc ? std::string(args[++i].ToUTF8()) : std::string();
        };
        if (arg == "--rom-dir") {
            worker.roms = next();
            worker.roms_explicit = true;
        } else if (arg == "--data-dir") {
            launch.data_folder = next();
        } else if (arg == "--config") {
            worker.config = next();
#ifdef __WXMSW__
        } else if (arg == "--monitor" || arg == "-monitor") {
            const wxString error = read_monitor_number(wxString::FromUTF8(next()), launch);
            if (!error.empty()) {
                return failure(error, "C64 Emulator", wxOK | wxCENTRE);
            }
        } else if (arg == "--monitor-id" || arg == "-monitorid") {
            launch.monitor_id_override = next();
#endif
        } else if (arg == "--smooth") {
            launch.screen_type_override = 0;
        } else if (arg == "--sharp") {
            launch.screen_type_override = 1;
        } else if (arg == "--crisp") {
            launch.screen_type_override = 2;
        } else if (arg == "--tv") {
            launch.screen_type_override = 3;
        } else if (arg == "--tv-preset") {
            const wxString error = read_tv_preset(wxString::FromUTF8(next()), launch);
            if (!error.empty()) {
                return failure(error, "C64 Emulator", wxOK | wxICON_ERROR);
            }
        } else if (arg == "--tv-dialog") {
            launch.tv_dialog_at_start = true;
        } else if (arg == "--keyboard-dialog") {
            launch.keyboard_dialog_at_start = true;
        } else if (arg == "--drive-light") {
            launch.drive_light_track = std::clamp(atoi(next().c_str()), 0, 99);
        } else if (arg == "--hide-toolbar") {
            launch.hide_toolbar = true;
        } else if (arg == "--smoke-test") {
            launch.house_smoke = true;
        } else if (arg == "--about") {
            launch.smoke_about = true;
        } else if (arg == "--smoke-ms") {
            launch.smoke_delay_ms = atoi(next().c_str());
        } else if (arg == "--screenshot") {
            launch.smoke_screenshot = wxString::FromUTF8(next());
        } else if (arg == "--smoke") {
            launch.smoke_output = next();
        } else if (arg == "--silent") {
            worker.silent = true;
        } else if (arg == "-cycle" || arg == "/cycle" || arg == "--cycle") {
            worker.cycle = true;
        } else if (arg == "--help") {
            return help_requested();
        } else if (arg.StartsWith("-")) {
            return failure("Unknown option: " + arg + "\nRun with --help for the list of options.",
                           "C64 Emulator", wxOK | wxICON_ERROR);
        } else {
            worker.startup = arg.ToUTF8().data();
        }
    }
    return ParseResult();
}

bool prepare_launch(LaunchOptions& launch, wxString* error) {
    Options& worker = launch.worker;
    if (!worker.startup.empty()) {
        worker.startup = absolute_utf8(worker.startup);
    }
    worker.roms = absolute_utf8(worker.roms) + "/";
    if (!worker.config.empty()) {
        worker.config = absolute_utf8(worker.config);
    }
    if (!launch.smoke_output.empty()) {
        launch.smoke_output = absolute_utf8(launch.smoke_output);
    }
    if (launch.house_smoke) {
        // Nothing of the user's is read or written: no audio, a scratch data folder.
        worker.silent = true;
        worker.roms_explicit = true;
        if (!launch.smoke_screenshot.empty()) {
            wxFileName shot(launch.smoke_screenshot);
            shot.MakeAbsolute();
            launch.smoke_screenshot = shot.GetFullPath();
        }
        if (launch.data_folder.empty()) {
            launch.data_folder = std::string((wxStandardPaths::Get().GetTempDir() + "/c64emu-smoke-test").ToUTF8());
        }
    }
    wxString data = executable_folder();
    if (!launch.data_folder.empty()) {
        data = wxString::FromUTF8(launch.data_folder);
    } else if (!wxFileExists(data + "/c64Emu.ini")) {
        data = wxStandardPaths::Get().GetUserDataDir();
    }
    if (!wxFileName::Mkdir(data, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL) && !wxDirExists(data)) {
        *error = "Cannot create the data folder:\n" + data;
        return false;
    }
    wxFileName data_path(data, wxEmptyString);
    data_path.MakeAbsolute();
    data = data_path.GetPath();
    wxSetWorkingDirectory(data);
    if (!launch.tv_user_preset_name.empty()) {
        // The preset folder is relative to the working directory, set just above.
        const wxString wanted = wxString::FromUTF8(launch.tv_user_preset_name.c_str());
        for (const TvPreset& preset : load_tv_presets()) {
            if (wanted.CmpNoCase(wxString::FromUTF8(preset.name.c_str())) == 0) {
                launch.tv_user_preset = preset;
                break;
            }
        }
        if (!launch.tv_user_preset) {
            *error = "There is no TV preset named \"" + wanted + "\" in\n" +
                     wxString::FromUTF8(tv_preset_folder().c_str());
            return false;
        }
    }
    if (worker.config.empty()) {
        worker.config = std::string((data + "/c64Emu.ini").ToUTF8());
    }
    // Read startup placement before the worker starts owning INI state.
    SetIniFile(worker.config.c_str());
    launch.initial_scale = std::clamp(get_config_int("Display", "Scale", 3), 1, 4);
    launch.show_toolbar = get_config_int("Display", "ShowToolbar", 1) != 0;
    launch.pause_inactive = get_config_int("Display", "PauseWhenInactive", 1) != 0;
    launch.capture_on_click = get_config_int("Display", "CaptureMouseOnClick", 0) != 0;
    launch.theme = get_config_string(std::string("Display"), std::string("Theme"), std::string("system"));
    launch.initial_pal = get_config_string(std::string("Video"), std::string("Standard"), std::string("NTSC")) == "PAL";
#ifdef __WXMSW__
    launch.starting_monitor =
        launch.monitor_override ? launch.monitor_override : get_config_int("main", "starting_monitor", 1);
    launch.starting_monitor_id = launch.monitor_override
        ? std::string()
        : get_config_string(std::string("main"), std::string("starting_monitor_id"), std::string());
    if (!launch.monitor_id_override.empty()) {
        launch.starting_monitor_id = launch.monitor_id_override;
    }
#endif
    return true;
}

}
