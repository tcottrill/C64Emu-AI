// Reset while a fastloader's code runs in the drive, then load again. The Reset button must leave
// the 1541 able to serve the KERNAL: on a real C64 the reset line also goes to the serial
// bus (IEC pin 6), so the drive reboots with the computer and drops any uploaded loader.
// Usage: diag_reset_load.exe [base] [d64] [hard|soft] [ntsc|pal]
//   hard (default): C64System::hard_reset(), what the Reset button does (C64 + drive): must pass
//   soft: C64System::reset() (C64 only): fails, the uploaded code keeps the drive
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

static void type_line(C64Bus& bus, const uint8_t* bytes, int n) {
    for (int i = 0; i < n && i < 10; ++i) bus.ram[0x0277 + i] = bytes[i];
    bus.ram[0x00C6] = (uint8_t)(n < 10 ? n : 10);
}

// LOAD"$",8 from ML at $C000; $FB = $AA when the KERNAL returns, $FC/$FD = end address.
static bool load_directory(C64System& sys, int max_frames, int* frames, uint16_t* end) {
    const uint8_t prog[] = {
        0xA9,0x24, 0x8D,0x40,0x03,
        0xA9,0x01, 0xA2,0x08, 0xA0,0x00, 0x20,0xBA,0xFF,
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,
        0x86,0xFC, 0x84,0xFD,
        0xA9,0xAA, 0x85,0xFB,
        0x4C,0x00,0x00
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    const uint16_t spin = 0xC000 + (uint16_t)(sizeof(prog) - 3);
    sys.bus.ram[0xC000 + sizeof(prog) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(prog) - 1] = spin >> 8;
    sys.bus.ram[0xFB] = 0;
    sys.cpu->set_pc(0xC000);
    for (int f = 0; f < max_frames; ++f) {
        sys.run_frame();
        if (sys.bus.ram[0xFB] == 0xAA) {
            *frames = f;
            *end = (uint16_t)(sys.bus.ram[0xFC] | (sys.bus.ram[0xFD] << 8));
            return *end > 0x0801 + 32;
        }
    }
    *frames = max_frames;
    *end = 0;
    return false;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string base = (argc > 1) ? argv[1] : "x64/Release";
    const std::string d64 = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";
    const bool hard = !((argc > 3) && std::string(argv[3]) == "soft");
    const bool pal = (argc > 4) && std::string(argv[4]) == "pal";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 77; }
    sys.set_video_standard(pal);
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("SKIP: no drive ROM\n"); return 77; }
    if (!sys.mount_d64(d64)) { std::printf("SKIP: cannot mount %s\n", d64.c_str()); return 77; }
    for (int i = 0; i < 240; ++i) sys.run_frame();

    // Do what a fastloader does: upload code into drive RAM with M-W and start it with M-E,
    // both sent over the command channel by the real KERNAL. The code (SEI; JMP *) stands for
    // a loader waiting on its own protocol: interrupts off, so ATN is no longer answered.
    const uint8_t mw[] = { 'M','-','W', 0x00,0x05, 0x04, 0x78, 0x4C,0x01,0x05 };   // $0500: SEI; JMP $0501
    const uint8_t me[] = { 'M','-','E', 0x00,0x05 };
    for (size_t i = 0; i < sizeof(mw); ++i) sys.bus.ram[0xC100 + i] = mw[i];
    for (size_t i = 0; i < sizeof(me); ++i) sys.bus.ram[0xC110 + i] = me[i];
    const uint8_t upload[] = {
        0xA9,0x0F, 0xA2,0x08, 0xA0,0x0F, 0x20,0xBA,0xFF,          // SETLFS 15,8,15
        0xA9,(uint8_t)sizeof(mw), 0xA2,0x00, 0xA0,0xC1, 0x20,0xBD,0xFF,   // SETNAM "M-W..."
        0x20,0xC0,0xFF,                                          // OPEN
        0xA9,0x0F, 0x20,0xC3,0xFF,                               // CLOSE 15
        0xA9,0x0F, 0xA2,0x08, 0xA0,0x0F, 0x20,0xBA,0xFF,          // SETLFS 15,8,15
        0xA9,(uint8_t)sizeof(me), 0xA2,0x10, 0xA0,0xC1, 0x20,0xBD,0xFF,   // SETNAM "M-E..."
        0x20,0xC0,0xFF,                                          // OPEN
        0xA9,0xAA, 0x85,0xFB,                                    // done
        0x4C,0x00,0x00
    };
    for (size_t i = 0; i < sizeof(upload); ++i) sys.bus.ram[0xC000 + i] = upload[i];
    const uint16_t spin = 0xC000 + (uint16_t)(sizeof(upload) - 3);
    sys.bus.ram[0xC000 + sizeof(upload) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(upload) - 1] = spin >> 8;
    sys.bus.ram[0xFB] = 0;
    sys.cpu->set_pc(0xC000);
    for (int i = 0; i < 600 && sys.bus.ram[0xFB] != 0xAA; ++i) sys.run_frame();
    for (int i = 0; i < 60; ++i) sys.run_frame();
    const uint16_t dpc = sys.bus.drive_lle.cpu_pc();
    const bool running = dpc >= 0x0500 && dpc <= 0x0503;
    std::printf("uploaded drive code: drive PC $%04X (%s)\n", dpc, running ? "running it" : "NOT running it");
    if (!running) { std::printf("SKIP: the upload did not start\n"); return 77; }

    if (hard) sys.hard_reset(); else sys.reset();
    for (int i = 0; i < 300; ++i) sys.run_frame();
    std::printf("after %s reset: drive PC $%04X\n", hard ? "hard" : "soft", sys.bus.drive_lle.cpu_pc());

    int frames = 0;
    uint16_t end = 0;
    const bool ok = load_directory(sys, 1800, &frames, &end);
    std::printf("LOAD\"$\",8 after reset: %s (frames=%d end=$%04X)\n", ok ? "loaded" : "FAILED", frames, end);
    std::printf(ok ? "RESET LOAD PASS\n" : "RESET LOAD FAIL\n");
    return ok ? 0 : 1;
}
