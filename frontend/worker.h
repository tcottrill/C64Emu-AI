// The emulation thread: runs the C64 at its own pace, takes commands from the window and
// publishes a Snapshot of its state after every step.
#pragma once
#include "c64_emu.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <string>
#include <memory>
#include <mutex>
#include <thread>

namespace frontend {

enum class Action {
    Stop,
    Key,
    Release,
    Active,
    Pause,
    Reset,
    Cart,
    Eject,
    Prg,
    Disk,
    Pal,
    Drive,
    Port,
    Scheme,
    Custom,
    Scale,
    Toolbar,    // value: 1 shows the button row, 0 hides it (saved as [Display] ShowToolbar)
    PauseInactive,   // value: 1 or 0 (saved as [Display] PauseWhenInactive)
    CaptureClick,    // value: 1 or 0 (saved as [Display] CaptureMouseOnClick)
    Setting,    // a window setting for the ini: [section] key = path (the worker owns the ini file)
    Warp,
    Monitor,
    Roms,
    Open,
    Keyboard,   // value: keyboard layout (c64keymap::KeyboardMode), path: serialized key overrides
    Tape,       // path: TAP image to attach to the datasette
    TapeControl,   // value: 0 play, 1 stop, 2 rewind, 3 eject
};

struct Command {
    Action action;
    int value = 0;
    int extra = 0;
    std::string path;
    std::string section, key;   // Action::Setting
    JoystickKeyConfig keys{};
};

struct Frame {
    std::array<uint32_t, C64_SCREEN_WIDTH * C64_SCREEN_HEIGHT> pixels{};
};

struct Snapshot {
    bool ready = false;
    bool done = false;
    bool loaded = false;
    bool basic_ready = false;
    bool paused = false;
    bool pal = false;
    bool lle = false;
    bool lle_available = false;
    bool warp = false;
    bool drive_led = false;           // the drive's light was on since the previous loop
    int drive_track = 0;              // the head's track; 0 when unknown (high-level drive)
    int tape = 0;                     // App_TapeState: 1 attached, 2 PLAY down, 4 at the end, 8 motor on
    int scale = 3;
    int port = 2;
    int scheme = 2;
    int keyboard_mode = 0;            // c64keymap::KeyboardMode
    std::string key_bindings;         // serialized key overrides (c64keymap::serialize_bindings)
    bool keyboard_released = true;
    uint64_t frames = 0;
    uint64_t revision = 0;
    uint64_t error_revision = 0;
    JoystickKeyConfig keys{};
    std::shared_ptr<const Frame> frame;
    std::string error;
    std::string notice;
    uint64_t notice_revision = 0;
    std::string roms;                 // ROM folder in use (UTF-8)
};

// roms_explicit: the ROM folder came from the command line and overrides the
// folder saved in the ini.
struct Options {
    std::string roms;
    std::string config;
    std::string startup;
    bool cycle = false;
    bool silent = false;
    bool roms_explicit = false;
};

class Worker {
public:
    ~Worker();
    void start(Options options);
    void post(Command command);
    Snapshot snapshot();
    void join();
    // Called on the worker thread after each newly published frame. Set it
    // before start(); it must only hand off to the UI thread.
    std::function<void()> on_frame;

private:
    void run(Options options);
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Command> commands_;
    Snapshot snapshot_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
};

}
