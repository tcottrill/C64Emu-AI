// Headless speed check: emulated frames per wall-clock second, bunched vs.
// cycle-accurate, idle at READY and while the LLE drive is loading.
// Usage: diag_bench.exe [base] [d64] [ca] [pal]
#include "commodore64.h"
#include <chrono>
#include <cstdio>
#include <string>

static void type_str(C64System& sys, const char* s) {
    while (*s) {
        int n = 0;
        for (; n < 10 && s[n]; ++n) sys.bus.ram[0x0277 + n] = (uint8_t)s[n];
        sys.bus.ram[0x00C6] = (uint8_t)n;
        s += n;
        for (int f = 0; f < 25; ++f) sys.run_frame();
    }
}

static double time_frames(C64System& sys, int n) {
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i) sys.run_frame();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

int main(int argc, char** argv) {
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";
    bool ca = false, pal = false;
    for (int i = 3; i < argc; ++i) { std::string a = argv[i]; if (a == "ca") ca = true; if (a == "pal") pal = true; }

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(pal);
    sys.set_cpu_cycle_accurate(ca);
    const double hz = pal ? 50.0 : 60.0;
    std::printf("mode=%s video=%s\n", ca ? "cycle-accurate" : "bunched", pal ? "PAL" : "NTSC");

    for (int i = 0; i < 200; ++i) sys.run_frame();
    double t = time_frames(sys, 600);
    std::printf("idle at READY : %6.1f fps = %5.2fx realtime\n", 600 / t, 600 / t / hz);

    if (sys.bus.drive_mode == C64Bus::DRIVE_LLE && sys.mount_d64(d64)) {
        type_str(sys, "LOAD\"*\",8,1\r");
        for (int i = 0; i < 60; ++i) sys.run_frame();
        int motor = 0;
        auto t0 = std::chrono::steady_clock::now();
        int n = 0;
        for (; n < 1200 && (n < 100 || sys.bus.drive_lle.motor_on()); ++n) { sys.run_frame(); motor += sys.bus.drive_lle.motor_on(); }
        t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("LLE loading   : %6.1f fps = %5.2fx realtime (%d frames, motor on %d)\n", n / t, n / t / hz, n, motor);
    }
    return 0;
}
