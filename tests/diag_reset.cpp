// Verifies that a C64 reset leaves the 1541 (and its mounted floppy) running,
// while hard_reset() power-cycles the drive. Models "cartridge + floppy, floppy
// still detected after reset".  Usage: diag_reset.exe [base] [d64]
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2]
        : "x64/Release/games/Street Rod (1989)(California Dreams)(Side A)(cr HTL).d64";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("FAIL: LLE not active\n"); return 2; }
    if (!sys.mount_d64(d64)) { std::printf("FAIL: mount\n"); return 2; }
    for (int i = 0; i < 400; ++i) sys.run_frame();          // boot to READY

    // Mark drive RAM and C64 RAM, then do a plain C64 reset.
    sys.bus.drive_lle.dbg_write(0x0500, 0xA5);
    sys.bus.ram[0xC000] = 0x5A;
    std::printf("before reset : drive[$0500]=%02X drvPC=$%04X trk=%d   C64[$C000]=%02X\n",
        sys.bus.drive_lle.dbg_read(0x0500), sys.bus.drive_lle.cpu_pc(),
        sys.bus.drive_lle.disk_track(), sys.bus.ram[0xC000]);

    sys.reset();
    for (int i = 0; i < 10; ++i) sys.run_frame();
    std::printf("after  reset : drive[$0500]=%02X drvPC=$%04X trk=%d   C64[$C000]=%02X\n",
        sys.bus.drive_lle.dbg_read(0x0500), sys.bus.drive_lle.cpu_pc(),
        sys.bus.drive_lle.disk_track(), sys.bus.ram[0xC000]);

    bool drive_preserved = (sys.bus.drive_lle.dbg_read(0x0500) == 0xA5);
    bool c64_was_reset   = (sys.bus.ram[0xC000] != 0x5A);
    std::printf("  drive RAM/state survives C64 reset : %s\n", drive_preserved ? "YES" : "NO");
    std::printf("  C64 actually reset                 : %s\n", c64_was_reset ? "YES" : "NO");

    // Floppy still detected? LOAD"$",8 after the reset and watch for drive activity.
    for (int i = 0; i < 250; ++i) sys.run_frame();          // back to READY
    const uint8_t cmd[] = { 0x4C,0x4F,0x41,0x44,0x22,0x24,0x22,0x2C,0x38,0x0D }; // LOAD"$",8
    for (int i = 0; i < 10; ++i) sys.bus.ram[0x0277 + i] = cmd[i];
    sys.bus.ram[0x00C6] = 10;
    bool motor_seen = false;
    for (int i = 0; i < 500; ++i) { sys.run_frame(); if (sys.bus.drive_lle.motor_on()) motor_seen = true; }
    std::printf("  floppy responds to LOAD after reset: %s\n", motor_seen ? "YES" : "NO");

    // hard_reset() must power-cycle the drive (clears its RAM).
    sys.bus.drive_lle.dbg_write(0x0500, 0xA5);
    sys.hard_reset();
    for (int i = 0; i < 5; ++i) sys.run_frame();
    bool drive_cleared = (sys.bus.drive_lle.dbg_read(0x0500) != 0xA5);
    std::printf("  hard_reset() power-cycles the drive: %s\n", drive_cleared ? "YES" : "NO");

    bool ok = drive_preserved && c64_was_reset && motor_seen && drive_cleared;
    std::printf("%s\n", ok ? "RESET TEST PASS" : "RESET TEST FAIL");
    return ok ? 0 : 1;
}
