#pragma once
#include "c64_emu.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace frontend {
enum class Action { Stop, Key, Release, Active, Pause, Reset, Cart, Eject, Prg, Disk, Pal, Drive, Port, Scheme, Custom, Scale, Warp, Monitor };
struct Command {
    Action action;
    int value=0, extra=0;
    std::string path;
    JoystickKeyConfig keys{};
};
struct Frame { std::array<uint32_t, C64_SCREEN_WIDTH*C64_SCREEN_HEIGHT> pixels{}; };
struct Snapshot {
    bool ready=false, done=false, loaded=false, basic_ready=false, paused=false, pal=false, lle=false, lle_available=false, warp=false;
    int scale=3, port=2, scheme=2;
    bool keyboard_released=true;
    uint64_t frames=0, revision=0, error_revision=0;
    JoystickKeyConfig keys{};
    std::shared_ptr<const Frame> frame;
    std::string error;
    std::string notice;
    uint64_t notice_revision=0;
};
struct Options { std::string roms, config, startup; bool cycle=false, silent=false; };
class Worker {
public:
    ~Worker();
    void start(Options options);
    void post(Command command);
    Snapshot snapshot();
    void join();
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
