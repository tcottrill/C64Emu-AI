// Headless directory-load bring-up: mount a .d64, run KERNAL LOAD"$",8 on the
// real C64 talking to the real 1541 DOS, and dump what loaded at $0801.
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

static void dump(C64System& sys, const char* tag) {
    C64Bus& b = sys.bus;
    std::printf("[%s] C64=$%04X DRV=$%04X ATN=%d CLK=%d DATA=%d  V1IFR=$%02X V2IFR=$%02X V2PB=$%02X trk=%d\n",
        tag, sys.cpu->get_pc(), b.drive_lle.cpu_pc(),
        b.iec.atn_low(), b.iec.clk_low(), b.iec.data_low(),
        b.drive_lle.via1_ref().getIFR(), b.drive_lle.via2_ref().getIFR(),
        b.drive_lle.via2_ref().getPortBOutput(), b.drive_lle.disk_track());
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(false);
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("FAIL: LLE not active\n"); return 2; }
    if (!sys.mount_d64(d64)) { std::printf("FAIL: mount %s\n", d64.c_str()); return 2; }
    std::printf("mounted %s\n", d64.c_str());

    for (int i = 0; i < 240; ++i) sys.run_frame();   // to READY
    dump(sys, "READY");

    // The drive's red LED (VIA2 PB3) as the status bar's light sees it: a sticky flag set whenever
    // the LED was on. Idle at READY it must be off. The boot may flash it, so drain, idle, check.
    sys.bus.drive_lle.take_led_seen();
    for (int i = 0; i < 120; ++i) sys.run_frame();
    const bool led_idle_before = sys.bus.drive_lle.take_led_seen();
    std::printf("LED idle at READY before the load: seen=%d now=%d\n", led_idle_before, sys.bus.drive_lle.led_on());

    // ML at $C000.  Default: LOAD"$",8 (directory, no seek, dest $0801).
    // With argv[3]=="file": LOAD"*",8,1 (first program, loads to its own address;
    // requires the drive to SEEK to the file's track -> validates the stepper).
    std::string mode = (argc > 3) ? argv[3] : "";
    bool file_mode = (mode == "file");
    bool dir1_mode = (mode == "dir1");           // LOAD"$",8,1 (loads dir to $0401)
    uint8_t name_ch = file_mode ? 0x2A : 0x24;   // '*' or '$'
    uint8_t lfs_sa  = (file_mode || dir1_mode) ? 0x01 : 0x00;   // SA 1 = use file's own addr
    const uint8_t prog[] = {
        0xA9,name_ch, 0x8D,0x40,0x03,          // LDA #name ; STA $0340
        0xA9,0x01, 0xA2,0x08, 0xA0,lfs_sa, 0x20,0xBA,0xFF,  // SETLFS 1,8,sa
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,  // SETNAM 1,$0340
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,  // LOAD A=0, dest $0801 (used iff SA=0)
        0x08,                                  // PHP (save carry/flags)
        0x85,0xFE,                             // STA $FE  (A = error code if carry set)
        0x68, 0x85,0x02,                       // PLA ; STA $02  (P; carry = bit0)
        0x86,0xFC, 0x84,0xFD,                  // STX $FC ; STY $FD (end addr)
        0xA9,0xAA, 0x85,0xFB,                  // LDA #$AA ; STA $FB (done)
        0x4C,0x32,0xC0                         // spin (addr fixed below)
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    // Fix the spin target to its own address.
    uint16_t spin = 0xC000 + (uint16_t)(sizeof(prog) - 3);
    sys.bus.ram[0xC000 + sizeof(prog) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(prog) - 1] = spin >> 8;
    sys.bus.ram[0xFB] = 0; sys.bus.ram[0xFC] = 0; sys.bus.ram[0xFD] = 0; sys.bus.ram[0xFE] = 0;
    sys.cpu->set_pc(0xC000);

    bool done = false; int frame = 0;
    bool led_during_load = false;
    for (; frame < 12000; ++frame) {
        sys.run_frame();
        led_during_load |= sys.bus.drive_lle.take_led_seen();
        if (sys.bus.ram[0xFB] == 0xAA) { done = true; break; }
        if (frame == 200) dump(sys, "t=3s");
        if (frame == 1000) dump(sys, "t=16s");
    }

    if (!done) { std::printf("\nHANG after %d frames.\n", frame); for(int i=0;i<10;i++){dump(sys,"hang"); sys.run_frame();} return 1; }

    uint16_t end = sys.bus.ram[0xFC] | (sys.bus.ram[0xFD] << 8);
    uint8_t pstat = sys.bus.ram[0x02];
    uint8_t acode = sys.bus.ram[0xFE];
    std::printf("\nLOAD done after %d frames. end=$%04X P=$%02X (carry=%d) A=$%02X\n",
        frame, end, pstat, pstat & 1, acode);
    int n = (end > 0x0801) ? (end - 0x0801) : 0;
    std::printf("directory bytes at $0801 (%d):\n", n);
    for (int i = 0; i < n && i < 400; ++i) {
        uint8_t c = sys.bus.ram[0x0801 + i];
        std::printf("%c", (c >= 32 && c < 127) ? c : '.');
    }
    std::printf("\n");
    // Success heuristic: a real directory has loaded several bytes and contains text.
    bool ok = (n > 32);
    std::printf(ok ? "RESULT: directory loaded\n" : "RESULT: nothing/too little loaded\n");

    // The light: off while idle, on during the load, off again once the DOS has gone idle.
    sys.bus.drive_lle.take_led_seen();
    for (int i = 0; i < 300; ++i) sys.run_frame();
    const bool led_idle_after = sys.bus.drive_lle.take_led_seen();
    std::printf("LED seen during the load: %d; idle 300 frames after it: seen=%d now=%d\n",
        led_during_load, led_idle_after, sys.bus.drive_lle.led_on());
    const bool led_ok = !led_idle_before && led_during_load && !led_idle_after;
    std::printf(led_ok ? "RESULT: LLE drive LED ok (off, on during load, off again)\n"
                       : "RESULT: LLE drive LED FAILED\n");
    ok = ok && led_ok;

    // The high-level drive has no LED: its flag is set when a serial trap serves a request. Run the
    // same load again on the same machine through the HLE drive (no drive ROM involved).
    sys.bus.drive_mode = C64Bus::DRIVE_HLE;
    if (!sys.mount_d64(d64)) { std::printf("FAIL: HLE mount %s\n", d64.c_str()); return 2; }
    sys.bus.disk.take_led_seen();
    for (int i = 0; i < 60; ++i) sys.run_frame();
    const bool hle_idle_before = sys.bus.disk.take_led_seen();
    sys.bus.ram[0xFB] = 0;
    sys.cpu->set_pc(0xC000);
    bool hle_done = false;
    bool hle_during = false;
    for (int i = 0; i < 600 && !hle_done; ++i) {
        sys.run_frame();
        hle_during |= sys.bus.disk.take_led_seen();
        hle_done = sys.bus.ram[0xFB] == 0xAA;
    }
    sys.bus.disk.take_led_seen();
    for (int i = 0; i < 60; ++i) sys.run_frame();
    const bool hle_idle_after = sys.bus.disk.take_led_seen();
    std::printf("HLE load done=%d end=$%04X; activity flag: idle before=%d during=%d idle after=%d\n",
        hle_done, sys.bus.ram[0xFC] | (sys.bus.ram[0xFD] << 8), hle_idle_before, hle_during, hle_idle_after);
    const bool hle_ok = hle_done && !hle_idle_before && hle_during && !hle_idle_after;
    std::printf(hle_ok ? "RESULT: HLE drive activity flag ok\n" : "RESULT: HLE drive activity flag FAILED\n");
    ok = ok && hle_ok;
    return ok ? 0 : 1;
}
