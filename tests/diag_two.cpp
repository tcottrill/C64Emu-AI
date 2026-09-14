// Reproduce the "second load hangs" bug: do LOAD"*",8,1 TWICE on a normal disk.
// Load #2 must seek the head back to track 18 to re-read the directory.
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

static void dump(C64System& sys, const char* tag) {
    C64Bus& b = sys.bus;
    std::printf("[%s] C64=$%04X DRV=$%04X ATN=%d CLK=%d DATA=%d V1IFR=$%02X V2IFR=$%02X V2PB=$%02X trk=%d FB=%02X\n",
        tag, sys.cpu->get_pc(), b.drive_lle.cpu_pc(),
        b.iec.atn_low(), b.iec.clk_low(), b.iec.data_low(),
        b.drive_lle.via1_ref().getIFR(), b.drive_lle.via2_ref().getIFR(),
        b.drive_lle.via2_ref().getPortBOutput(), b.drive_lle.disk_track(),
        b.ram[0xFB]);
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(false);
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("FAIL: LLE not active\n"); return 2; }
    if (!sys.mount_d64(d64)) { std::printf("FAIL mount\n"); return 2; }
    for (int i = 0; i < 240; ++i) sys.run_frame();

    // ML at $C000: two sequential LOAD"*",8,1 ; FB=$01 after first, $AA after second.
    const uint8_t prog[] = {
        // --- load #1 ---
        0xA9,0x2A, 0x8D,0x40,0x03,                         // LDA #'*' ; STA $0340
        0xA9,0x01, 0xA2,0x08, 0xA0,0x01, 0x20,0xBA,0xFF,  // SETLFS 1,8,1
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,  // SETNAM 1,$0340
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,  // LOAD
        0xA9,0x01, 0x85,0xFB,                             // FB=1 (first done)
        // --- load #2: LOAD"$",8 (directory) -> forces a long seek back to track 18 ---
        0xA9,0x24, 0x8D,0x40,0x03,                         // LDA #'$' ; STA $0340
        0xA9,0x01, 0xA2,0x08, 0xA0,0x00, 0x20,0xBA,0xFF,  // SETLFS 1,8,0
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,  // SETNAM 1,$0340
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,  // LOAD
        0xA9,0xAA, 0x85,0xFB,                             // FB=$AA (second done)
        0x4C,0x00,0xC0                                     // spin (fixed below)
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    uint16_t spin = 0xC000 + (uint16_t)(sizeof(prog) - 3);
    sys.bus.ram[0xC000 + sizeof(prog) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(prog) - 1] = spin >> 8;
    sys.bus.ram[0xFB] = 0;
    sys.cpu->set_pc(0xC000);

    int first_frame = -1;
    for (int frame = 0; frame < 12000; ++frame) {
        sys.run_frame();
        uint8_t fb = sys.bus.ram[0xFB];
        if (fb == 0x01 && first_frame < 0) {
            first_frame = frame;
            std::printf("LOAD#1 done at frame %d (head now at track %d)\n", frame, sys.bus.drive_lle.disk_track());
        }
        // Trace the head track during load#2's seek back to the directory (track 18).
        if (first_frame >= 0 && fb != 0xAA && ((frame - first_frame) % 20 == 0) && (frame - first_frame) < 200)
            std::printf("  load#2 +%3d: head track=%d  C64=$%04X DRV=$%04X\n",
                frame - first_frame, sys.bus.drive_lle.disk_track(), sys.cpu->get_pc(), sys.bus.drive_lle.cpu_pc());
        if (fb == 0xAA) { std::printf("LOAD#2 (directory) done at frame %d (delta %d)  (BOTH OK)\n", frame, frame-first_frame); return 0; }
    }

    std::printf("\nHANG: FB=$%02X (1=stuck in 2nd load, 0=stuck in 1st)\n", sys.bus.ram[0xFB]);
    for (int i = 0; i < 12; ++i) { dump(sys, "hang"); sys.run_frame(); }
    return 1;
}
