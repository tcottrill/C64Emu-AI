// Reproduce the HLE "DEVICE NOT PRESENT": force HLE drive mode, mount a disk into
// the HLE, and LOAD"$",8. Reports whether the KERNAL-trap path served the directory.
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

static C64System sys;

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";

    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(false);
    sys.bus.drive_mode = C64Bus::DRIVE_HLE;          // force HLE
    std::printf("drive_mode forced HLE (=%d)\n", (int)sys.bus.drive_mode);
    if (!sys.mount_d64(d64)) { std::printf("mount failed\n"); return 2; }
    std::printf("mounted %s into HLE\n", d64.c_str());

    for (int i = 0; i < 240; ++i) sys.run_frame();   // to READY

    // ML: LOAD"$",8,0 -> $0801 ; carry/err -> $02 ; done -> $FB.
    const uint8_t prog[] = {
        0xA9,0x24, 0x8D,0x40,0x03,                          // LDA #'$' ; STA $0340
        0xA9,0x01, 0xA2,0x08, 0xA0,0x00, 0x20,0xBA,0xFF,    // SETLFS 1,8,0
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,    // SETNAM 1,$0340
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,    // LOAD A=0 -> $0801
        0x08, 0x68, 0x85,0x02,                              // PHP;PLA;STA $02 (P/carry)
        0xA9,0xAA, 0x85,0xFB,                               // STA $FB done
        0x4C,0x00,0xC0                                      // spin (patched)
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    uint16_t spin = 0xC000 + (uint16_t)(sizeof(prog) - 3);
    sys.bus.ram[0xC000 + sizeof(prog) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(prog) - 1] = spin >> 8;
    sys.bus.ram[0xFB] = 0;
    sys.cpu->set_pc(0xC000);

    bool done = false; int frame = 0;
    for (; frame < 1200; ++frame) {
        sys.run_frame();
        if (sys.bus.ram[0xFB] == 0xAA) { done = true; break; }
    }
    if (!done) { std::printf("HANG: LOAD never returned (C64 PC=$%04X)\n", sys.cpu->get_pc()); return 1; }

    uint8_t carry = sys.bus.ram[0x02] & 1;
    std::printf("LOAD returned at frame %d  carry=%d (1=error/device-not-present)\n", frame, carry);
    std::printf("dir @ $0801: \"");
    for (int i = 0; i < 120; ++i) {
        uint8_t c = sys.bus.ram[0x0801 + i];
        std::printf("%c", (c >= 32 && c < 127) ? c : '.');
    }
    std::printf("\"\nRESULT: %s\n", carry ? "FAIL (HLE did not serve)" : "HLE served the directory");
    return carry ? 1 : 0;
}
