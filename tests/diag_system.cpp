// Full-system headless repro for the INPUT#15 (TALK/receive) hang.
// Runs the REAL C64 KERNAL + REAL 1541 DOS over the IEC bus, injects a small
// ML routine equivalent to: OPEN 15,8,15 : <read status bytes> : CLOSE 15,
// then reports completion or dumps where BOTH CPUs are stuck.
//
// Build: cl /std:c++17 /EHsc /I. tests\diag_system.cpp commodore64.cpp VICII.cpp
//        sid_6581.cpp cia_6526.cpp commodore1541.cpp c1541_lle.cpp via6522.cpp
//        cpu_6502.cpp sys_log.cpp iniFile.cpp host/input/padin_xinput.cpp host/input/pad_to_joystick.cpp ...
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

static void dump(C64System& sys, const char* tag) {
    C64Bus& b = sys.bus;
    std::printf("[%s] C64_PC=$%04X  DRV_PC=$%04X  ATN=%d CLK=%d DATA=%d  "
                "VIA1 IFR=$%02X IER=$%02X PB=$%02X  VIA2 IFR=$%02X PB=$%02X\n",
        tag,
        sys.cpu->get_pc(), b.drive_lle.cpu_pc(),
        b.iec.atn_low(), b.iec.clk_low(), b.iec.data_low(),
        b.drive_lle.via1_ref().getIFR(), b.drive_lle.via1_ref().getIER(),
        b.drive_lle.via1_ref().getPortBOutput(),
        b.drive_lle.via2_ref().getIFR(), b.drive_lle.via2_ref().getPortBOutput());
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // unbuffered so we see output before any crash
    std::string base = (argc > 1) ? argv[1] : "x64/Release";

    std::printf("START base=%s\n", base.c_str());
    static C64System sys;   // ~1.1MB (cart ROM banks) - too big for the stack
    std::printf("constructed\n");
    if (!sys.init(base)) { std::printf("init failed (base=%s)\n", base.c_str()); return 2; }
    std::printf("init ok\n");
    sys.set_video_standard(false);   // NTSC; ensures cycles_per_frame is set
    std::printf("video set; cycles_per_frame=%d drive_mode=%d\n", sys.bus.cycles_per_frame, (int)sys.bus.drive_mode);
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) {
        std::printf("FAIL: LLE drive not active (DOS ROM not found under %s)\n", base.c_str());
        return 2;
    }

    // Let the KERNAL/BASIC finish power-up to READY, drive to idle.
    for (int i = 0; i < 240; ++i) sys.run_frame();
    dump(sys, "READY");

    // ML routine at $C000 (RAM): SETLFS 15,8,15; SETNAM 0; OPEN; CHKIN 15;
    // loop { READST; if !=0 break; CHRIN -> $0500,Y; INY } ; STY $FC; CLRCHN; CLOSE 15;
    // LDA #$AA STA $FB ; spin.
    const uint8_t prog[] = {
        0xA9,0x0F, 0xA2,0x08, 0xA0,0x0F, 0x20,0xBA,0xFF,   // C000 SETLFS 15,8,15
        0xA9,0x00, 0x20,0xBD,0xFF,                         // C009 SETNAM 0
        0x20,0xC0,0xFF,                                    // C00E OPEN
        0xA2,0x0F, 0x20,0xC6,0xFF,                         // C011 CHKIN 15
        0xA0,0x00,                                         // C016 LDY #0
        0x20,0xB7,0xFF,                                    // C018 READST
        0xD0,0x0A,                                         // C01B BNE +0x0A -> C027
        0x20,0xCF,0xFF,                                    // C01D CHRIN
        0x99,0x00,0x05,                                    // C020 STA $0500,Y
        0xC8,                                              // C023 INY
        0x4C,0x18,0xC0,                                    // C024 JMP $C018
        0x84,0xFC,                                         // C027 STY $FC (count)
        0x20,0xCC,0xFF,                                    // C029 CLRCHN
        0xA9,0x0F, 0x20,0xC3,0xFF,                         // C02C CLOSE 15
        0xA9,0xAA, 0x85,0xFB,                              // C031 done flag
        0x4C,0x35,0xC0                                     // C035 spin
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    sys.bus.ram[0xFB] = 0x00;          // completion flag
    sys.bus.ram[0xFC] = 0x00;          // byte count
    sys.cpu->set_pc(0xC000);

    // Run, polling for completion; detect hang.
    bool done = false;
    int frame = 0;
    for (; frame < 600; ++frame) {
        sys.run_frame();
        if (sys.bus.ram[0xFB] == 0xAA) { done = true; break; }
        if (frame == 120) dump(sys, "t=2s");
        if (frame == 360) dump(sys, "t=6s");
    }

    if (done) {
        int n = sys.bus.ram[0xFC];
        std::printf("\nCOMPLETED after %d frames. Received %d bytes:\n  \"", frame, n);
        for (int i = 0; i < n; ++i) {
            uint8_t c = sys.bus.ram[0x0500 + i];
            std::printf("%c", (c >= 32 && c < 127) ? c : '.');
        }
        std::printf("\"\n  status code (first 2 chars) should be '73'\n");
        return 0;
    }

    std::printf("\nHANG: not completed after %d frames.\n", frame);
    for (int i = 0; i < 12; ++i) { dump(sys, "hang"); sys.run_frame(); }
    return 1;
}
