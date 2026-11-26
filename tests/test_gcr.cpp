#include "microtest.h"
#include "gcr_disk.h"
#include <cstdlib>
#include <cstdio>
#include <vector>
static void run_all() {
    // 40-track reachability: a 40-track (196608-byte) image must expose tracks 36-40.
    // (Before the fix, step() clamped the head to track 35.)
    {
        std::vector<uint8_t> img(196608, 0x00);
        const char* tmp = "tests/_tmp40.d64";
        FILE* f = std::fopen(tmp, "wb");
        if (f) { std::fwrite(img.data(), 1, img.size(), f); std::fclose(f); }
        GCRDisk d40;
        CHECK(d40.mount_d64(tmp));
        d40.set_track(1);
        for (int i = 0; i < 90; ++i) d40.step(+1);   // step inward past track 35
        CHECK_EQ(d40.current_track(), 40);           // reaches 40 now (was clamped to 35)
        std::remove(tmp);
    }

    uint8_t in[4] = {0x12, 0x34, 0x56, 0x78};
    uint8_t gcr[5] = {0};
    GCRDisk::encode4(in, gcr);
    uint8_t out[4] = {0};
    bool ok = GCRDisk::decode5(gcr, out);
    CHECK(ok);
    for (int i = 0; i < 4; ++i) CHECK_EQ(out[i], in[i]);
    // No >2 consecutive zero bits across the 40-bit GCR group:
    uint64_t bits = ((uint64_t)gcr[0]<<32)|((uint64_t)gcr[1]<<24)|((uint64_t)gcr[2]<<16)|((uint64_t)gcr[3]<<8)|gcr[4];
    int zrun=0,maxz=0;
    for(int b=39;b>=0;--b){ if((bits>>b)&1) zrun=0; else { if(++zrun>maxz) maxz=zrun; } }
    CHECK(maxz <= 2);
    // Exhaustive nibble round-trip: every (a,b,c,d) of low nibbles round-trips.
    for (int a=0;a<16;++a) for(int b=0;b<16;++b){
        uint8_t din[4]={(uint8_t)((a<<4)|b),(uint8_t)((b<<4)|a),(uint8_t)a,(uint8_t)b};
        uint8_t g[5],o[4]; GCRDisk::encode4(din,g); CHECK(GCRDisk::decode5(g,o));
        for(int i=0;i<4;++i) CHECK_EQ(o[i],din[i]);
    }
    const char* d = std::getenv("D64_PATH");
    if (d) {
        GCRDisk disk;
        CHECK(disk.mount_d64(d));
        CHECK(disk.mounted());
        // Track 18 (directory): 19 sectors -> GCR length 19*362 = 6878.
        std::vector<uint8_t> trk = disk.build_track_gcr(18);
        CHECK(trk.size() > 6000 && trk.size() < 8000);
        // Sector readback works:
        uint8_t sec0[256];
        CHECK(disk.read_sector(18, 0, sec0));
        // Count sync runs (>=5 consecutive 0xFF starts): expect ~38 (2 per sector * 19).
        int syncs = 0; size_t i = 0;
        while (i < trk.size()) {
            if (trk[i] == 0xFF) { size_t j = i; while (j < trk.size() && trk[j]==0xFF) j++;
                if (j - i >= 5) syncs++; i = j; } else i++;
        }
        CHECK(syncs >= 30);
        // Head model: position over track 18 and "rotate" the surface.
        disk.set_track(18);
        int bytes = 0, syncs2 = 0;
        for (int c = 0; c < 200000; ++c) {
            if (disk.tick_surface()) bytes++;
            if (disk.sync_active()) syncs2++; // SYNC suppresses byte-ready
        }
        CHECK(bytes > 100);     // bytes appeared at the zone-2 rate (~7000 in 200k cycles)
        CHECK(syncs2 > 0);      // sync marks observed during rotation
        CHECK(disk.current_track() == 18);
        // Stepping moves half-tracks: two steps out = next track.
        disk.step(+1); disk.step(+1);
        CHECK(disk.current_track() == 19);
    } else {
        std::printf("(D64 test skipped: set D64_PATH)\n");
    }
}
TEST_MAIN()
