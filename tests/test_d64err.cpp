// D64 error-info bytes: mount the 175531-byte variant, verify each FDC error
// code is stamped into the rebuilt GCR (so the real DOS reports 20/21/22/23/
// 27/29), and that a flush round-trip preserves the error table.
#include "microtest.h"
#include "gcr_disk.h"
#include <cstdio>
#include <cstring>
#include <vector>

// Scan a raw GCR track like the DOS does: for each >=5-byte sync run, decode
// the following block. Records headers (by sector) and the data block that
// follows each header.
struct SecInfo {
    bool hdr_seen = false;
    bool hdr_cks_ok = false;
    uint8_t hdr_id2 = 0, hdr_id1 = 0;
    bool data_seen = false;
    uint8_t data_id = 0;      // first byte of the data block (0x07 when intact)
    bool data_cks_ok = false;
};
static void scan_track(const std::vector<uint8_t>& g, int track, SecInfo out[21]) {
    size_t n = g.size(), i = 0;
    int cur_hdr = -1;
    while (i < n) {
        if (g[i] != 0xFF) { i++; continue; }
        size_t s = i; while (s < n && g[s] == 0xFF) s++;
        if (s - i < 5 || s + 5 > n) { i = s; continue; }
        uint8_t b4[4];
        GCRDisk::decode5(&g[s], b4);
        if (b4[0] == 0x08 && s + 10 <= n) {                    // header block
            uint8_t hb[8];
            GCRDisk::decode5(&g[s], hb);
            GCRDisk::decode5(&g[s + 5], hb + 4);
            int sec = hb[2];
            if (hb[3] == (uint8_t)track && sec >= 0 && sec < 21) {
                out[sec].hdr_seen = true;
                out[sec].hdr_cks_ok = (hb[1] == (uint8_t)(hb[2] ^ hb[3] ^ hb[4] ^ hb[5]));
                out[sec].hdr_id2 = hb[4];
                out[sec].hdr_id1 = hb[5];
                cur_hdr = sec;
            }
            i = s + 10;
        } else if (s + 325 <= n) {                              // data-block candidate
            uint8_t db[260];
            for (int k = 0; k < 65; ++k) GCRDisk::decode5(&g[s + k * 5], db + k * 4);
            if (cur_hdr >= 0) {
                SecInfo& si = out[cur_hdr];
                si.data_seen = true;
                si.data_id = db[0];
                uint8_t cs = 0;
                for (int k = 0; k < 256; ++k) cs ^= db[1 + k];
                si.data_cks_ok = (db[257] == cs);
                cur_hdr = -1;
            }
            i = s + 325;
        } else i = s;
    }
}

static void run_all() {
    // --- Build a synthetic 35-track error-info image ---------------------------
    std::vector<uint8_t> img(174848, 0x00);
    size_t bam = GCRDisk::d64_offset(18, 0);
    img[bam + 0xA2] = 'A';                       // disk ID
    img[bam + 0xA3] = 'B';
    for (int s = 0; s < 21; ++s)                 // distinctive data on track 1
        std::memset(&img[GCRDisk::d64_offset(1, s)], 0x10 + s, 256);
    std::vector<uint8_t> errs(683, 0x01);        // 1 = OK
    auto sec_idx = [](int t, int s) { return GCRDisk::d64_offset(t, s) / 256; };
    errs[sec_idx(1, 0)] = 0x05;                  // 23: data checksum error
    errs[sec_idx(1, 1)] = 0x02;                  // 20: header not found
    errs[sec_idx(1, 2)] = 0x0B;                  // 29: disk ID mismatch
    errs[sec_idx(1, 3)] = 0x09;                  // 27: header checksum error
    errs[sec_idx(1, 4)] = 0x04;                  // 22: data block not present
    errs[sec_idx(1, 5)] = 0x03;                  // 21: no sync
    const char* tmp = "tests/_tmp_err.d64";
    { FILE* f = std::fopen(tmp, "wb");
      CHECK(f != nullptr);
      std::fwrite(img.data(), 1, img.size(), f);
      std::fwrite(errs.data(), 1, errs.size(), f);
      std::fclose(f); }

    GCRDisk disk;
    CHECK(disk.mount_d64(tmp));
    CHECK(disk.has_error_info());
    CHECK_EQ(disk.sector_error(1, 0), 0x05);
    CHECK_EQ(disk.sector_error(1, 6), 0x01);
    CHECK_EQ(disk.sector_error(35, 16), 0x01);   // last sector indexes cleanly

    // --- The rebuilt GCR must carry the deliberate damage ----------------------
    SecInfo si[21];
    scan_track(disk.build_track_gcr(1), 1, si);

    // clean control sector: everything intact, IDs match the BAM
    CHECK(si[6].hdr_seen && si[6].hdr_cks_ok && si[6].data_seen);
    CHECK_EQ(si[6].data_id, 0x07);
    CHECK(si[6].data_cks_ok);
    CHECK_EQ(si[6].hdr_id1, (uint8_t)'A');
    CHECK_EQ(si[6].hdr_id2, (uint8_t)'B');

    CHECK(si[0].hdr_seen && si[0].hdr_cks_ok);   // 23: header fine...
    CHECK_EQ(si[0].data_id, 0x07);
    CHECK(!si[0].data_cks_ok);                   // ...data checksum bad

    CHECK(!si[1].hdr_seen);                      // 20: header never recognized

    CHECK(si[2].hdr_seen && si[2].hdr_cks_ok);   // 29: self-consistent header...
    CHECK_EQ(si[2].hdr_id1, (uint8_t)('A' ^ 0xFF));  // ...with the WRONG disk ID
    CHECK_EQ(si[2].hdr_id2, (uint8_t)('B' ^ 0xFF));

    CHECK(si[3].hdr_seen && !si[3].hdr_cks_ok);  // 27: header checksum bad

    CHECK(si[4].hdr_seen && si[4].data_seen);    // 22: data block ID missing
    CHECK(si[4].data_id != 0x07);

    CHECK(!si[5].hdr_seen && !si[5].data_seen);  // 21: no sync -> sector invisible

    // --- Flush round-trip must preserve the error table ------------------------
    disk.set_track(1);
    int got = 0;                                 // rotate two bytes under the head
    for (int c = 0; c < 200 && got < 2; ++c) if (disk.tick_surface()) got++;
    CHECK_EQ(got, 2);
    disk.write_byte_at_head(0x55);               // dirty a header byte, without changing sector payloads
    disk.flush_track();
    CHECK(disk.flush_to_file());
    { FILE* f = std::fopen(tmp, "rb");
      CHECK(f != nullptr);
      std::fseek(f, 0, SEEK_END);
      CHECK_EQ((long)std::ftell(f), 175531L);    // still an error-info .d64
      std::fclose(f); }
    GCRDisk disk2;
    CHECK(disk2.mount_d64(tmp));
    CHECK_EQ(disk2.sector_error(1, 0), 0x05);    // errors survived the flush
    CHECK_EQ(disk2.sector_error(1, 5), 0x03);
    std::remove(tmp);
}
TEST_MAIN()
