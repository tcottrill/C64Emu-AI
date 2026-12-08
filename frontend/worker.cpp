#include "worker.h"
#include "file_kind.h"
#include "iniFile.h"
#include "host/audio/mixer.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <stdexcept>

namespace frontend {

Worker::~Worker() {
    post({Action::Stop});
    join();
}

void Worker::start(Options options) {
    thread_ = std::thread(&Worker::run, this, std::move(options));
}

void Worker::join() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

void Worker::post(Command command) {
    if (command.action == Action::Stop) {
        stop_ = true;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        commands_.push_back(std::move(command));
    }
    wake_.notify_one();
}

Snapshot Worker::snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

void Worker::run(Options options) {
    Snapshot state;
    bool active = true;
    bool paused = false;
    bool audio_paused = false;
    bool bindings_dirty = true;
    try {
        SetIniFile(options.config.c_str());
        state.scale = std::clamp(get_config_int("Display", "Scale", 3), 1, 4);
        App_SetSilent(options.silent);
        // ROM folder: the command line wins, then the folder saved in the ini,
        // then the default beside the executable.
        const char* missing_roms =
            "Cannot load the C64 ROMs (BASIC, KERNAL and characters). "
            "Use File > Set ROM Folder to choose the folder that contains them.";
        auto boot = [&](const std::string& folder) {
            state.roms = folder;
            App_SetRomDirectory(folder, options.cycle);
            state.loaded = App_Init();
            return state.loaded;
        };
        const std::string saved = options.roms_explicit
                                      ? std::string()
                                      : get_config_string(std::string("Paths"), std::string("RomDir"), std::string());
        if (saved.empty() || !boot(saved)) {
            boot(options.roms);
        }
        if (!state.loaded) {
            state.error = missing_roms;
            ++state.error_revision;
        }
        auto unknown_kind = [&](const std::string& path) {
            state.notice.clear();
            state.error = "Cannot tell what kind of file this is: " + path +
                          "\nUse File > Load Disk, Load PRG, Load Tape or Load Cart to choose.";
            ++state.error_revision;
        };
        // from_open: the kind was guessed by Action::Open, so a cartridge also gets a notice
        // (inserting one resets the C64, which the user did not ask for by name).
        auto load = [&](Action action, const std::string& path, bool notify = true, bool from_open = false) {
            state.notice.clear();
            std::string reason;
            bool ok = action == Action::Cart   ? App_LoadRom(path)
                      : action == Action::Prg  ? App_LoadPRG(path)
                      : action == Action::Tape ? App_LoadTape(path, reason)
                                               : App_LoadDisk(path);
            state.error = ok ? "" : "Unable to load: " + path + (reason.empty() ? "" : "\n" + reason);
            ++state.error_revision;
            if (ok && notify &&
                (action == Action::Prg || action == Action::Disk || action == Action::Tape ||
                 (from_open && action == Action::Cart))) {
                state.notice = action == Action::Prg    ? "PRG loaded. Type RUN and press ENTER if needed."
                               : action == Action::Disk ? "Disk mounted. Use LOAD\"$\",8 to list."
                               : action == Action::Tape ? "Tape attached. Type LOAD and press ENTER, then choose "
                                                          "File > Tape > Play. Type RUN when it says READY."
                                                        : "Cartridge inserted. The machine was reset.";
                ++state.notice_revision;
            }
        };
        auto action_of = [](FileKind kind) {
            return kind == FileKind::Program ? Action::Prg
                   : kind == FileKind::Disk  ? Action::Disk
                   : kind == FileKind::Tape  ? Action::Tape
                                             : Action::Cart;
        };
        // Startup execution precedes interactive readiness and housekeeping.
        if (state.loaded && !options.startup.empty() && !stop_) {
            const FileKind kind = detect_file_kind(options.startup);
            if (kind == FileKind::Unknown) {
                unknown_kind(options.startup);
            } else {
                if (kind == FileKind::Program) {
                    for (int frame = 0; frame < 600 && !stop_ && !App_BasicReady(); ++frame) {
                        App_Update();
                    }
                    if (!stop_ && !App_BasicReady()) {
                        state.error = "BASIC did not become ready for startup PRG.";
                        ++state.error_revision;
                    }
                }
                if (!stop_ && state.error.empty()) {
                    load(action_of(kind), options.startup, false);
                }
            }
        }
        state.ready = true;
        auto deadline = std::chrono::steady_clock::now();
        while (!stop_) {
            std::deque<Command> pending;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                pending.swap(commands_);
            }
            // Every queued command runs, also when a stop is already pending:
            // a setting chosen just before closing the window must be saved.
            for (const auto& c : pending) {
                switch (c.action) {
                case Action::Stop:
                    break;
                case Action::Key:
                    if (active && !paused) {
                        App_KeyCallback(c.value, 0, c.extra, 0);
                    }
                    break;
                case Action::Release:
                    App_ReleaseInput();
                    break;
                case Action::Active:
                    active = c.value != 0;
                    App_ReleaseInput();
                    break;
                case Action::Pause:
                    paused = c.value != 0;
                    App_ReleaseInput();
                    break;
                case Action::Reset:
                    App_ReleaseInput();
                    App_Reset();
                    break;
                case Action::Cart:
                case Action::Prg:
                case Action::Disk:
                case Action::Tape:
                    load(c.action, c.path);
                    break;
                case Action::TapeControl:
                    App_TapeControl(c.value);
                    break;
                case Action::Open: {
                    const FileKind kind = detect_file_kind(c.path);
                    if (kind == FileKind::Unknown) {
                        unknown_kind(c.path);
                    } else {
                        load(action_of(kind), c.path, true, true);
                    }
                    break;
                }
                case Action::Eject:
                    App_ReleaseInput();
                    App_EjectCartridge();
                    break;
                // The mixer restarts unmuted: have the pause state re-applied below.
                case Action::Pal:
                    App_ReleaseInput();
                    App_SetVideoStandard(c.value != 0);
                    audio_paused = false;
                    break;
                case Action::Drive:
                    App_SetDriveMode(c.value != 0);
                    break;
                case Action::Port:
                    App_ReleaseInput();
                    App_SetJoystickPort(c.value);
                    break;
                case Action::Scheme:
                    App_ReleaseInput();
                    App_SetJoystickKeyScheme(JoystickKeyScheme(c.value));
                    break;
                case Action::Custom:
                    App_ReleaseInput();
                    App_SetJoystickKeys(c.keys);
                    break;
                case Action::Scale:
                    state.scale = std::clamp(c.value, 1, 4);
                    set_config_int("Display", "Scale", state.scale);
                    break;
                case Action::Toolbar:
                    set_config_int("Display", "ShowToolbar", c.value != 0 ? 1 : 0);
                    break;
                case Action::PauseInactive:
                    set_config_int("Display", "PauseWhenInactive", c.value != 0 ? 1 : 0);
                    break;
                case Action::CaptureClick:
                    set_config_int("Display", "CaptureMouseOnClick", c.value != 0 ? 1 : 0);
                    break;
                case Action::Setting:
                    set_config_string(c.section, c.key, c.path);
                    break;
                case Action::Warp:
                    App_ToggleWarp();
                    break;
                case Action::Keyboard:
                    App_SetKeyboardMode(c.value);
                    App_SetKeyBindings(c.path);
                    bindings_dirty = true;
                    break;
                case Action::Monitor:
                    set_config_int("main", "starting_monitor", c.value);
                    set_config_string("main", "starting_monitor_id", c.path.c_str());
                    break;
                case Action::Roms:
                    // Without ROMs the machine never started: boot it now from
                    // the chosen folder. A running machine keeps its ROMs and
                    // uses the new folder from the next start.
                    state.notice.clear();
                    if (state.loaded) {
                        set_config_string("Paths", "RomDir", c.path.c_str());
                        state.error.clear();
                        state.notice = "ROM folder saved. It will be used the next time the emulator starts.";
                        ++state.notice_revision;
                    } else if (boot(c.path)) {
                        bindings_dirty = true;       // the boot read the keyboard settings from the ini
                        set_config_string("Paths", "RomDir", c.path.c_str());
                        state.error.clear();
                    } else {
                        state.error = "No C64 ROMs were found in: " + c.path +
                                      "\nExpected basic.901226-01.bin, kernal.901227-02.bin and "
                                      "characters.901225-01.bin.";
                    }
                    ++state.error_revision;
                    break;
                }
            }
            if (stop_) {
                break;
            }
            state.paused = paused || !active;
            if (state.paused != audio_paused && !options.silent) {
                if (state.paused) {
                    pause_audio();
                    mixer_flush();
                } else {
                    restore_audio();
                }
                audio_paused = state.paused;
            }
            const auto now = std::chrono::steady_clock::now();
            const bool due = now >= deadline;
            if (state.loaded && !state.paused && due) {
                App_Update();
            }
            state.pal = App_IsPAL();
            state.lle = App_IsDriveLLE();
            state.lle_available = App_DriveLLEAvailable();
            state.keyboard_mode = App_GetKeyboardMode();
            if (bindings_dirty) {
                state.key_bindings = App_GetKeyBindings();   // only rebuilt after a change
                bindings_dirty = false;
            }
            state.port = App_GetJoystickPort();
            state.scheme = App_GetJoystickKeyScheme();
            state.keys = App_GetJoystickKeys();
            state.frames = App_FrameCount();
            state.warp = App_WarpActive();
            state.basic_ready = App_BasicReady();
            state.drive_led = App_TakeDriveLed();   // once per loop: it clears the drive's sticky flag
            state.drive_track = App_DriveTrack();
            state.tape = App_TapeState();
            state.keyboard_released = App_KeyboardReleased();
            const bool new_frame = !state.frame || (!state.paused && due);
            if (new_frame) {
                auto frame = std::make_shared<Frame>();
                if (auto pixels = App_GetDisplayBuffer()) {
                    std::copy_n(pixels, frame->pixels.size(), frame->pixels.begin());
                } else {
                    // No picture yet (no ROMs): a synthetic test pattern, shifting with every frame.
                    static const uint32_t palette[] = {
                        0xFF000000, 0xFFFFFFFF, 0xFF880000, 0xFFAAFFEE, 0xFFCC44CC, 0xFF00CC55, 0xFF0000AA, 0xFFEEEE77,
                        0xFFDD8855, 0xFF664400, 0xFFFF7777, 0xFF333333, 0xFF777777, 0xFFAAFF66, 0xFF0088FF, 0xFFBBBBBB};
                    for (int y = 0; y < 262; ++y) {
                        for (int x = 0; x < 384; ++x) {
                            frame->pixels[y * 384 + x] = palette[((x ^ y) + state.revision) & 15];
                        }
                    }
                }
                state.frame = std::move(frame);
            }
            ++state.revision;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_ = state;
            }
            if (new_frame && on_frame) {
                on_frame();
            }
            if (due) {
                deadline = std::max(deadline + std::chrono::microseconds(1000000 / App_GetFPS()),
                                    std::chrono::steady_clock::now());
            }
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait_until(lock, deadline, [&] { return stop_ || !commands_.empty(); });
        }
    } catch (const std::exception& e) {
        state.error = e.what();
    }
    App_Shutdown();
    state.done = true;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_ = state;
    }
}

}
