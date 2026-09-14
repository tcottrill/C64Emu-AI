// Drives a real DOS full-format (N0:NAME,ID) on the LLE drive and checks the head
// steps through all 35 tracks. A short-track (pre-fix) build makes the format's
// gap math fail verify -> error 21 -> it aborts early (head never reaches t35).
// Usage: diag_format.exe [base] [scratch_d64]
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

// Type a string into the editor via the keyboard buffer, 10 PETSCII chars at a time.
static void type_str(C64System& sys, const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        int n = 0;
        for (; n < 10 && i < s.size(); ++n, ++i) sys.bus.ram[0x0277 + n] = (uint8_t)s[i];
        sys.bus.ram[0x00C6] = (uint8_t)n;
        for (int f = 0; f < 25; ++f) sys.run_frame();
    }
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "tests/scratch.d64";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("FAIL: LLE not active\n"); return 2; }
    if (!sys.mount_d64(d64)) { std::printf("FAIL: mount %s\n", d64.c_str()); return 2; }
    for (int i = 0; i < 400; ++i) sys.run_frame();          // boot to READY

    std::string cmd = "OPEN15,8,15,\"N0:T,01\"";            // full format (with ID)
    cmd += '\r';
    type_str(sys, cmd);

    int maxtrk = 0, mintrk = 99; bool motor_ever = false;
    for (int i = 0; i < 8000; ++i) {
        sys.run_frame();
        int t = sys.bus.drive_lle.disk_track();
        if (t > maxtrk) maxtrk = t;
        if (t < mintrk) mintrk = t;
        if (sys.bus.drive_lle.motor_on()) motor_ever = true;
        if (i % 1000 == 0)
            std::printf("f%5d drvtrk=%2d motor=%d drvPC=$%04X\n",
                i, t, sys.bus.drive_lle.motor_on() ? 1 : 0, sys.bus.drive_lle.cpu_pc());
    }
    std::printf("format head sweep: tracks %d..%d  motor_ever=%d\n", mintrk, maxtrk, motor_ever);
    bool full = (maxtrk >= 34);
    std::printf("%s\n", full ? "FORMAT REACHED ALL TRACKS (no early error-21 abort)"
                              : "FORMAT ABORTED EARLY (verify failed / error 21)");

    // After a full format the in-memory disk ID (stamped into regenerated sector
    // headers) must equal the ID the format wrote into the BAM (track 18, $A2/$A3),
    // else reads give error 29 (disk id mismatch).
    GCRDisk& gd = sys.bus.drive_lle.disk_ref();
    uint8_t bam[256]; bool got = gd.read_sector(18, 0, bam);
    std::printf("BAM disk ID = %02X %02X   regenerated-header ID = %02X %02X\n",
        bam[0xA2], bam[0xA3], gd.cur_id1(), gd.cur_id2());
    bool id_ok = got && bam[0xA2] == gd.cur_id1() && bam[0xA3] == gd.cur_id2();
    std::printf("%s\n", id_ok ? "DISK ID CONSISTENT (no error 29)" : "DISK ID MISMATCH (error 29)");
    return (full && id_ok) ? 0 : 1;
}
