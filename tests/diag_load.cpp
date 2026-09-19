// Clean LLE load test. Default = bunched model; pass "ca" to exercise the opt-in
// cycle-accurate model. Logs the C64 PC / drive state so we can see load progress.
// Usage: diag_load.exe [base] [d64] [ca] [pal]
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

static void type_line(C64Bus& bus, const uint8_t* b, int n) {
    for (int i = 0; i < n && i < 10; ++i) bus.ram[0x0277 + i] = b[i];
    bus.ram[0x00C6] = (uint8_t)(n < 10 ? n : 10);
}
// Type an arbitrary-length PETSCII string via the editor (10-byte buffer chunks).
static void type_str(C64System& sys, const char* s) {
    while (*s) {
        int n = 0;
        for (; n < 10 && s[n]; ++n) sys.bus.ram[0x0277 + n] = (uint8_t)s[n];
        sys.bus.ram[0x00C6] = (uint8_t)n;
        s += n;
        for (int f = 0; f < 25; ++f) sys.run_frame();
    }
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2]
        : "x64/Release/games/Street Rod (1989)(California Dreams)(Side A)(cr HTL).d64";
    bool ca = false, pal = false, sa1 = false, hack = false;
    for (int i = 3; i < argc; ++i) { std::string a = argv[i]; if (a == "ca") ca = true; if (a == "pal") pal = true; if (a == "sa1") sa1 = true; if (a == "hack") hack = true; }
    { extern void set_raster_loader_ba_hack(bool b); set_raster_loader_ba_hack(hack); }
    if (d64.size() > 4 && d64.substr(d64.size() - 4) == ".g64") sa1 = true;   // originals auto-run via load address

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(pal);
    sys.set_cpu_cycle_accurate(ca);
    if (ca) sys.bus.drive_lle.set_cycle_accurate(true);   // also cycle-accurate the DRIVE CPU (fiber)
    std::printf("mode=%s%s video=%s\n", ca ? "CYCLE-ACCURATE C64" : "bunched",
        ca ? "+DRIVE" : "", pal ? "PAL" : "NTSC");
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("FAIL: LLE not active\n"); return 2; }
    if (!sys.mount_d64(d64)) { std::printf("FAIL: mount\n"); return 2; }
    std::printf("d64=%s\n", d64.c_str());

    for (int i = 0; i < 300; ++i) sys.run_frame();
    if (sa1) {
        // LOAD"*",8,1 — load to the file's own address; it auto-runs (warm-start hijack). No RUN.
        type_str(sys, "LOAD\"*\",8,1\r");
    } else {
        const uint8_t cmd_load[] = { 0x4C,0x4F,0x41,0x44,0x22,0x2A,0x22,0x2C,0x38,0x0D };
        type_line(sys.bus, cmd_load, sizeof(cmd_load));
        for (int i = 0; i < 1500; ++i) sys.run_frame();
        const uint8_t cmd_run[] = { 0x52,0x55,0x4E,0x0D };
        type_line(sys.bus, cmd_run, sizeof(cmd_run));
    }

    for (int frame = 0; frame < 16000; ++frame) {
        bool press = (frame % 140) < 30;
        if (press) { sys.key_down(C64Keyboard::C64_KEY_SPACE); sys.set_joystick_button(2, C64Joystick::JOY_FIRE, true); }
        else       { sys.key_up(C64Keyboard::C64_KEY_SPACE);   sys.set_joystick_button(2, C64Joystick::JOY_FIRE, false); }
        sys.run_frame();
        if (frame % 2000 == 0)
            std::printf("f%5d C64=$%04X DRV=$%04X motor=%d trk=%d\n",
                frame, sys.cpu->get_pc(), sys.bus.drive_lle.cpu_pc(),
                sys.bus.drive_lle.motor_on() ? 1 : 0, sys.bus.drive_lle.disk_track());
    }
    std::printf("END C64=$%04X DRV=$%04X motor=%d\n",
        sys.cpu->get_pc(), sys.bus.drive_lle.cpu_pc(), sys.bus.drive_lle.motor_on() ? 1 : 0);
    return 0;
}
