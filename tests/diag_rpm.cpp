// Verifies each track's GCR length now yields ~300 rpm (capacity * cycles_per_byte
// ~= 200000 drive cycles per revolution).  Usage: diag_rpm.exe [d64]
#include "gcr_disk.h"
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    std::string d64 = (argc > 1) ? argv[1]
        : "x64/Release/games/Street Rod (1989)(California Dreams)(Side A)(cr HTL).d64";
    GCRDisk disk;
    if (!disk.mount_d64(d64)) { std::printf("mount failed: %s\n", d64.c_str()); return 2; }

    int tr[] = { 1, 17, 18, 24, 25, 30, 31, 35 };
    bool ok = true;
    for (int t : tr) {
        size_t len = disk.build_track_gcr(t).size();
        int cpb = GCRDisk::cycles_per_byte(t);
        double cyc = (double)len * cpb;
        double rpm = 60.0e6 / cyc;
        bool good = (rpm > 299.0 && rpm < 301.0);
        ok &= good;
        std::printf("track %2d: %4zu bytes x %2d = %6.0f cyc/rev -> %6.2f rpm  %s\n",
            t, len, cpb, cyc, rpm, good ? "OK" : "BAD");
    }
    std::printf("%s\n", ok ? "RPM OK (~300)" : "RPM FAIL");
    return ok ? 0 : 1;
}
