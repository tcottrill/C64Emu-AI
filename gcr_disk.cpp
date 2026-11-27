#include "gcr_disk.h"
#include <fstream>
#include <cstring>
#include <filesystem>
#include <algorithm>
const uint8_t GCRDisk::GCR_ENCODE[16] = {
    0x0A,0x0B,0x12,0x13,0x0E,0x0F,0x16,0x17,
    0x09,0x19,0x1A,0x1B,0x0D,0x1D,0x1E,0x15
};
void GCRDisk::encode4(const uint8_t in[4], uint8_t out[5]) {
    uint8_t n[8] = { (uint8_t)(in[0]>>4),(uint8_t)(in[0]&15),
                     (uint8_t)(in[1]>>4),(uint8_t)(in[1]&15),
                     (uint8_t)(in[2]>>4),(uint8_t)(in[2]&15),
                     (uint8_t)(in[3]>>4),(uint8_t)(in[3]&15) };
    uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) bits = (bits<<5) | GCR_ENCODE[n[i]];  // 40 bits
    for (int i = 0; i < 5; ++i) out[i] = (uint8_t)(bits >> (32 - 8*i));
}
bool GCRDisk::decode5(const uint8_t in[5], uint8_t out[4]) {
    static int8_t dec[32]; static bool init=false;
    if(!init){ for(int i=0;i<32;++i)dec[i]=-1; for(int i=0;i<16;++i)dec[GCR_ENCODE[i]]=(int8_t)i; init=true; }
    uint64_t bits=0; for(int i=0;i<5;++i) bits=(bits<<8)|in[i];   // 40 bits
    uint8_t nib[8]; bool ok=true;
    for(int i=0;i<8;++i){ uint8_t code=(bits>>(35-5*i))&0x1F; int8_t d=dec[code]; if(d<0){ok=false;d=0;} nib[i]=(uint8_t)d; }
    for(int i=0;i<4;++i) out[i]=(nib[2*i]<<4)|nib[2*i+1];
    return ok;
}
// Accepts BOTH .d64 (decoded sectors) and .g64 (raw GCR per half-track). The .g64
// path carries the exact on-disk bytes (custom sync/gaps, half-tracks) that a .d64
// can't represent. Read electronics operate on bits; no analog flux-file import.
bool GCRDisk::mount_d64(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    if (!f) return false;
    std::streamsize n = f.tellg();
    if (n < 12) return false;
    f.seekg(0);
    std::vector<uint8_t> buf((size_t)n);
    f.read(reinterpret_cast<char*>(buf.data()), n);
    if (!f) return false;

    // .g64 raw-GCR image? (signature "GCR-1541")
    if (n >= 8 && std::memcmp(buf.data(), "GCR-1541", 8) == 0) {
        if (!load_g64(buf)) return false;
        image_path = path;
        return true;
    }

    // .d64 sector image (35- or 40-track), plain or with appended per-sector
    // error info (683/768 FDC error bytes; copy protections rely on those
    // deliberate read errors, so they must survive into the rebuilt GCR).
    size_t base;
    int tracks;
    if      (n == 174848 || n == 175531) { base = 174848; tracks = 35; }
    else if (n == 196608 || n == 197376) { base = 196608; tracks = 40; }
    else return false;
    image_path = path;
    g64 = false; g64_track.clear(); g64_spd.clear(); g64_offsets.clear(); g64_image.clear();
    error_info.clear();
    if ((size_t)n > base)
        error_info.assign(buf.begin() + base, buf.end());
    buf.resize(base);
    image = std::move(buf);
    is_mounted = true;
    track_dirty = image_dirty = false;
    max_track = tracks;                              // 40-track image reaches tracks 36-40
    size_t bam = d64_offset(18, 0);                  // disk ID in track 18 sector 0 BAM
    id1 = image[bam + 0xA2];
    id2 = image[bam + 0xA3];
    // Rebuild the GCR under the head from the NEW image. Without this the drive
    // keeps serving the previous disk's track until the next seek -> a disk swap
    // is invisible if the program reads the track the head is already on.
    rebuild_current_track(false);
    head_pos = 0; head_bit = media_phase = cycle_accum = 0;
    was_writing = false; noise_lfsr = 0x2545F491; reset_reader();
    return true;
}

// Parse a .g64: header (sig, version, #half-tracks, max-track-size), a 4-byte
// little-endian track-offset table, a 4-byte speed-zone table, then per-track
// [u16 length][GCR bytes]. We keep the raw GCR for each half-track verbatim.
bool GCRDisk::load_g64(const std::vector<uint8_t>& d) {
    if (d.size() < 12 || d[8] != 0) return false;
    auto rd16 = [&](size_t o) -> uint32_t {
        return (o + 1 < d.size()) ? ((uint32_t)d[o] | ((uint32_t)d[o + 1] << 8)) : 0; };
    auto rd32 = [&](size_t o) -> uint32_t {
        return (o + 3 < d.size()) ? ((uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) |
               ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24)) : 0; };

    int nht = d[9];                                  // number of half-tracks (usually 84)
    if (nht <= 0 || nht > 168) return false;
    size_t off_tbl = 12;
    size_t spd_tbl = off_tbl + 4 * (size_t)nht;
    if (spd_tbl + 4 * (size_t)nht > d.size()) return false;

    // Validate into temporary storage: malformed media must not replace a
    // mounted disk (or redirect later write-back to the rejected filename).
    std::vector<std::vector<uint8_t>> tracks(nht), speeds(nht);
    std::vector<uint32_t> offsets(nht);
    int maxt = 18;
    for (int i = 0; i < nht; ++i) {
        uint32_t toff = rd32(off_tbl + 4 * i);
        if (toff != 0) {
            if (toff < spd_tbl + 4 * (size_t)nht || (size_t)toff + 2 > d.size()) return false;
            uint32_t len = rd16(toff);
            if (!len || len > rd16(10) || (size_t)toff + 2 + len > d.size()) return false;
            tracks[i].assign(d.begin() + toff + 2, d.begin() + toff + 2 + len);
            offsets[i] = toff + 2;
        }
        uint32_t soff = rd32(spd_tbl + 4 * i);
        speeds[i].assign(tracks[i].size(), (uint8_t)soff);
        if (soff >= 4 && !tracks[i].empty()) {
            size_t bytes = (tracks[i].size() + 3) / 4;
            if (soff < spd_tbl + 4 * (size_t)nht || (size_t)soff > d.size() || bytes > d.size() - soff) return false;
            for (size_t b = 0; b < tracks[i].size(); ++b)
                speeds[i][b] = (d[soff + b / 4] >> (6 - 2 * (b % 4))) & 3;
        }
        if (!tracks[i].empty()) { int t = (i / 2) + 1; if (t > maxt) maxt = t; }
    }

    g64_track = std::move(tracks); g64_spd = std::move(speeds);
    g64_offsets = std::move(offsets); g64_image = d;
    g64 = true;
    is_mounted = true;
    image.clear();
    error_info.clear();                               // errors live in the raw GCR itself
    track_dirty = image_dirty = false;
    max_track = maxt;
    id1 = id2 = 0;                                    // headers come from the raw GCR, not regenerated
    rebuild_current_track(false);
    head_pos = 0; head_bit = media_phase = cycle_accum = 0;
    was_writing = false; noise_lfsr = 0x2545F491; reset_reader();
    return true;
}
void GCRDisk::unmount() {
    image.clear(); error_info.clear(); cur_track_gcr.clear();
    g64_track.clear(); g64_spd.clear(); g64_offsets.clear(); g64_image.clear(); g64 = false;
    is_mounted = false;
    // Nothing is left to write: a later flush must not touch the old file.
    image_path.clear();
    track_dirty = image_dirty = false;
    track_prefix.clear();track_clocks = 3200000;rotation_clock = 0;
    head_pos = 0; head_bit = media_phase = cycle_accum = 0;
    was_writing = false; reset_reader();
}

uint8_t GCRDisk::sector_error(int track, int sector) const {
    if (error_info.empty()) return 1;                 // 1 = OK (no error)
    size_t idx = d64_offset(track, sector) / 256;
    return (idx < error_info.size()) ? error_info[idx] : (uint8_t)1;
}

int GCRDisk::sectors_per_track(int t) {
    if (t >= 1  && t <= 17) return 21;
    if (t >= 18 && t <= 24) return 19;
    if (t >= 25 && t <= 30) return 18;
    return 17;                                       // 31-35 (and 36-40)
}
size_t GCRDisk::d64_offset(int t, int s) {
    size_t off = 0;
    for (int tr = 1; tr < t; ++tr) off += (size_t)sectors_per_track(tr) * 256;
    return off + (size_t)s * 256;
}
bool GCRDisk::read_sector(int t, int s, uint8_t out[256]) const {
    if (!is_mounted) return false;
    size_t off = d64_offset(t, s);
    if (off + 256 > image.size()) return false;
    for (int i = 0; i < 256; ++i) out[i] = image[off + i];
    return true;
}

// Helper (file-local): GCR-encode nbytes (multiple of 4) appending to out.
static void emit_gcr_block(std::vector<uint8_t>& out, const uint8_t* data, int nbytes) {
    for (int i = 0; i < nbytes; i += 4) {
        uint8_t g[5]; GCRDisk::encode4(&data[i], g);
        for (int j = 0; j < 5; ++j) out.push_back(g[j]);
    }
}
std::vector<uint8_t> GCRDisk::build_track_gcr(int t) {
    std::vector<uint8_t> out;
    if (!is_mounted) return out;
    int nsec = sectors_per_track(t);
    for (int s = 0; s < nsec; ++s) {
        uint8_t data[256]; read_sector(t, s, data);
        // FDC error code from the image's error table (1 = OK). The deliberate
        // damage is stamped into the regenerated GCR so the real DOS/protection
        // code sees the same read error it would on the original disk.
        uint8_t err = sector_error(t, s);
        bool no_sync = (err == 3);                    // 21: sector unreadable, no sync at all
        // Header: sync + 8-byte header block (->10 GCR) + gap
        for (int i = 0; i < 5; ++i) out.push_back(no_sync ? 0x55 : 0xFF);
        uint8_t hid2 = id2, hid1 = id1;
        if (err == 0x0B) { hid2 ^= 0xFF; hid1 ^= 0xFF; }  // 29: wrong (self-consistent) disk ID
        uint8_t hdr[8] = { 0x08, (uint8_t)(s ^ t ^ hid2 ^ hid1),
                           (uint8_t)s, (uint8_t)t, hid2, hid1, 0x0F, 0x0F };
        if (err == 2) hdr[0] = 0x00;                  // 20: header block never recognized
        if (err == 9) hdr[1] ^= 0xFF;                 // 27: header checksum error
        emit_gcr_block(out, hdr, 8);
        for (int i = 0; i < 9; ++i) out.push_back(0x55);
        // Data: sync + 260-byte data block (->325 GCR) + gap
        for (int i = 0; i < 5; ++i) out.push_back(no_sync ? 0x55 : 0xFF);
        uint8_t blk[260];
        blk[0] = (err == 4) ? 0x00 : 0x07;            // 22: data block ID missing
        uint8_t cs = 0;
        for (int i = 0; i < 256; ++i) { blk[1 + i] = data[i]; cs ^= data[i]; }
        blk[257] = (err == 5) ? (uint8_t)(cs ^ 0xFF) : cs;   // 23: data checksum error
        blk[258] = 0x00; blk[259] = 0x00;
        emit_gcr_block(out, blk, 260);
        for (int i = 0; i < 8; ++i) out.push_back(0x55);
    }
    // Pad the remainder of the physical track with gap ($55) so a full revolution
    // is the real ~200000 cycles (300 rpm) and the format gap math has a true track
    // length to work with. $55 never forms a sync run and decode skips it.
    for (size_t cap = (size_t)track_capacity(t); out.size() < cap; )
        out.push_back(0x55);
    return out;
}

// --- Head / rotation model (Task C) -----------------------------------------
void GCRDisk::set_track(int t) {
    flush_track();              // keep writes made on the track being left
    half_track = t * 2;
    rebuild_current_track();
}
void GCRDisk::step(int dir) {
    int old_ht = half_track;
    half_track += dir;
    if (half_track < 2) half_track = 2;
    int max_ht = g64 ? (int)g64_track.size() + 1 : max_track * 2;
    if (half_track > max_ht) half_track = max_ht;
    // .g64 holds distinct GCR per half-track (copy protection lives between tracks),
    // so re-seat on ANY half-track move; .d64 only differs by full track.
    bool moved = g64 ? (half_track != old_ht) : (half_track / 2 != old_ht / 2);
    if (moved) {
        flush_track();                       // commit writes to the OLD track before moving
        rebuild_current_track();
    }
}
void GCRDisk::rebuild_current_track(bool preserve_phase) {
    const uint32_t old_clock = rotation_clock, old_length = track_clocks;
    if (g64) {
        cur_ht = half_track;
        int idx = half_track - 2;            // half_track 2 -> .g64 entry 0 (track 1.0)
        if (idx >= 0 && idx < (int)g64_track.size() && !g64_track[idx].empty())
            cur_track_gcr = g64_track[idx];
        else
            cur_track_gcr.clear();           // unformatted half-track: nothing under the head
        cur_track_num = half_track / 2;
    } else {
        int t = half_track / 2;
        if (t < 1) t = 1;
        if (t > max_track) t = max_track;
        cur_track_num = t;
        cur_track_gcr = build_track_gcr(t);
    }
    rebuild_track_clocks();
    speed_dirty = speed_unsaved = false;
    rotation_clock = preserve_phase ? (uint32_t)(uint64_t(old_clock)*track_clocks/old_length) : 0;
    head_pos = 0;head_bit = media_phase = 0;
    if(!cur_track_gcr.empty()) {
        head_pos = size_t(std::upper_bound(track_prefix.begin(),track_prefix.end(),rotation_clock)-track_prefix.begin()-1);
        const int period = (track_prefix[head_pos+1]-track_prefix[head_pos])/8;
        const int within = rotation_clock-track_prefix[head_pos];
        head_bit = within/period;media_phase = within%period;
    }
    // A new head position cannot retain the previous track's partial byte or
    // SYNC history. The noise generator itself continues across seeks.
    reset_reader();
}

// Cumulative 16 MHz clocks at each byte boundary of the track under the head,
// from the speed zone each byte was recorded at.
void GCRDisk::rebuild_track_clocks() {
    track_prefix.assign(cur_track_gcr.size()+1,0);
    for(size_t i=0;i<cur_track_gcr.size();++i) {
        const int zone = g64 ? g64_spd[cur_ht-2][i] : (32-cycles_per_byte(cur_track_num))/2;
        track_prefix[i+1] = track_prefix[i] + 8*(64-4*zone);
    }
    track_clocks = cur_track_gcr.empty() ? 3200000 : track_prefix.back();
}

// --- Write-back ---------------------------------------------------------------
void GCRDisk::write_byte_at_head(uint8_t b) {
    if (cur_track_gcr.empty()) return;
    // tick_surface() already advanced head_pos past the byte just under the head.
    size_t pos = (head_pos == 0) ? cur_track_gcr.size() - 1 : head_pos - 1;
    cur_track_gcr[pos] = b;
    track_dirty = true;
    // A byte is recorded at the density the drive writes with, whatever was on
    // the track before: it has to read back at that density. A G64 keeps a speed
    // zone per byte; a D64 has one fixed zone per track and cannot store this.
    if (g64 && density >= 0) {
        const int idx = cur_ht - 2;
        if (idx >= 0 && idx < (int)g64_spd.size() && pos < g64_spd[idx].size() &&
            g64_spd[idx][pos] != (uint8_t)density) {
            g64_spd[idx][pos] = (uint8_t)density;
            speed_dirty = speed_unsaved = true;
        }
    }
}

// Store the speed zones of G64 entry idx in the image: one zone number in the
// speed table when the whole track uses it, else a 2-bits-per-byte block.
void GCRDisk::store_g64_speed(int idx) {
    const std::vector<uint8_t>& zones = g64_spd[idx];
    const size_t table = 12 + 4 * (size_t)g64_image[9] + 4 * (size_t)idx;
    auto put32 = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) g64_image[at + i] = (uint8_t)(v >> (8 * i)); };
    auto get32 = [&](size_t at) { return (uint32_t)g64_image[at] | ((uint32_t)g64_image[at+1] << 8) |
                                         ((uint32_t)g64_image[at+2] << 16) | ((uint32_t)g64_image[at+3] << 24); };
    if (zones.empty()) return;
    bool uniform = true;
    for (uint8_t z : zones) uniform = uniform && z == zones[0];
    if (uniform) { put32(table, zones[0]); return; }
    // Mixed zones need a block of ceil(max track size / 4) bytes. Use the
    // track's own block when it has one, otherwise append one to the image.
    const size_t block_bytes = ((size_t)g64_image[10] + ((size_t)g64_image[11] << 8) + 3) / 4;
    size_t block = get32(table);
    if (block < 4 || block + block_bytes > g64_image.size()) {
        block = g64_image.size();
        g64_image.resize(block + block_bytes, 0);
        put32(table, (uint32_t)block);
    }
    std::fill(g64_image.begin() + block, g64_image.begin() + block + block_bytes, (uint8_t)0);
    for (size_t b = 0; b < zones.size() && b / 4 < block_bytes; ++b)
        g64_image[block + b / 4] |= (uint8_t)((zones[b] & 3) << (6 - 2 * (b % 4)));
}

void GCRDisk::flush_track() {
    if (!track_dirty) return;
    if (g64) {                               // keep raw GCR writes in the per-half-track store
        int idx = cur_ht - 2;
        if (idx >= 0 && idx < (int)g64_track.size()) {
            g64_track[idx] = cur_track_gcr;
            std::memcpy(g64_image.data() + g64_offsets[idx], cur_track_gcr.data(), cur_track_gcr.size());
            // Shared/overlapping track records must read the same bytes in
            // this session as they will after the image is reopened.
            const size_t begin = g64_offsets[idx], end = begin + cur_track_gcr.size();
            for (size_t other = 0; other < g64_track.size(); ++other) {
                size_t off = g64_offsets[other], len = g64_track[other].size();
                if (len && off < end && off + len > begin)
                    std::memcpy(g64_track[other].data(), g64_image.data() + off, len);
            }
            if (speed_unsaved) { store_g64_speed(idx); speed_unsaved = false; }
            image_dirty = true;
        }
        track_dirty = false;
        return;
    }
    if (decode_track_to_image(cur_track_num)) image_dirty = true;
    track_dirty = false;
}

bool GCRDisk::flush_to_file() {
    if (!image_dirty || image_path.empty()) return false;
    // Write a sibling temporary file and rename it over the image, so a failed
    // or short write (disk full, locked file) never truncates the original.
    const auto target = std::filesystem::u8path(image_path);
    const auto temp = std::filesystem::u8path(image_path + ".tmp");
    std::error_code ec;
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        const auto& output = g64 ? g64_image : image;
        f.write(reinterpret_cast<const char*>(output.data()), (std::streamsize)output.size());
        if (!g64 && !error_info.empty())    // keep the error-info variant a valid error-info .d64
            f.write(reinterpret_cast<const char*>(error_info.data()), (std::streamsize)error_info.size());
        f.flush();
        if (!f) { f.close(); std::filesystem::remove(temp, ec); return false; }
    }
    std::filesystem::rename(temp, target, ec);
    if (ec) { std::filesystem::remove(temp, ec); return false; }
    image_dirty = false;
    return true;
}

// Scan the current-track GCR for header/data block pairs and write each decoded
// 256-byte sector back into the image. Inverse of build_track_gcr(); unwritten
// sectors round-trip unchanged (encode/decode are exact inverses).
bool GCRDisk::decode_track_to_image(int track) {
    if (!is_mounted || cur_track_gcr.empty()) return false;
    const std::vector<uint8_t>& g = cur_track_gcr;
    size_t n = g.size();
    bool any = false;
    bool have_hdr = false;   // a data block is only attributed to the sector of a
                             // directly preceding decoded header - otherwise (e.g.
                             // an error-info sector whose header is deliberately
                             // unrecognizable) it would overwrite the WRONG sector
    size_t i = 0;
    while (i < n) {
        if (g[i] != 0xFF) { i++; continue; }
        size_t s = i; while (s < n && g[s] == 0xFF) s++;     // skip the sync run
        if (s - i < 5) { i = s; continue; }                  // not a real sync mark
        if (s + 5 > n) break;
        uint8_t in5[5], out4[4];
        for (int k = 0; k < 5; k++) in5[k] = g[s + k];
        decode5(in5, out4);
        if (out4[0] == 0x08) {                                // header block (10 GCR -> 8)
            if (s + 10 > n) break;
            uint8_t hb[8];
            decode5(&g[s],     hb);
            decode5(&g[s + 5], hb + 4);
            last_hdr_sec = hb[2];                             // hb = {08, csum, sec, trk, id2, id1, 0F, 0F}
            // A full format rewrites the disk ID into every header; track it so
            // build_track_gcr keeps regenerating headers that match the (new) BAM
            // ID -> no DOS error 29. But never learn the ID from a header that
            // build_track_gcr deliberately damaged (error-info sector) - that
            // would poison the ID with the ^0xFF "wrong disk ID" of an error 29.
            if (sector_error(track, hb[2]) == 1) { id2 = hb[4]; id1 = hb[5]; }
            have_hdr = true;
            i = s + 10;
        } else if (out4[0] == 0x07) {                         // data block (325 GCR -> 260)
            if (s + 325 > n) break;
            uint8_t db[260];
            for (int gi = 0; gi < 65; gi++) decode5(&g[s + gi * 5], db + gi * 4);
            size_t off = d64_offset(track, last_hdr_sec);     // db = {07, 256 data, csum, 00, 00}
            if (have_hdr && last_hdr_sec < (uint8_t)sectors_per_track(track) && off + 256 <= image.size()) {
                bool changed = false;
                for (int k = 0; k < 256; k++) {
                    if (image[off + k] != db[1 + k]) changed = true;
                    image[off + k] = db[1 + k];
                }
                // A genuine rewrite of an errored sector clears its error (as a
                // real drive writing fresh flux would); an unchanged round-trip
                // must NOT clear it, or a mere flush would repair the protection.
                if (changed && !error_info.empty()) {
                    size_t idx = off / 256;
                    if (idx < error_info.size()) error_info[idx] = 1;
                }
                any = true;
            }
            have_hdr = false;
            i = s + 325;
        } else {
            i = s;
        }
    }
    return any;
}
int GCRDisk::cycles_per_byte(int t) {
    if (t >= 1  && t <= 17) return 26;   // zone 3
    if (t >= 18 && t <= 24) return 28;   // zone 2
    if (t >= 25 && t <= 30) return 30;   // zone 1
    return 32;                           // zone 0 (31-35)
}
// Raw GCR bytes per track. capacity * cycles_per_byte ~= 200000 drive cycles = one
// 300 rpm revolution, so the drive reads the correct 300 rpm and the DOS format
// sizes its inter-sector gaps to a full-length track (short tracks -> error 21).
int GCRDisk::track_capacity(int t) {
    if (t >= 1  && t <= 17) return 7692;   // zone 3 (x26 = 199992)
    if (t >= 18 && t <= 24) return 7142;   // zone 2 (x28 = 199976)
    if (t >= 25 && t <= 30) return 6666;   // zone 1 (x30 = 199980)
    return 6250;                           // zone 0 (x32 = 200000)
}
// Speed zone the flux under the head was WRITTEN with (0-3).
int GCRDisk::written_speed() const {
    if (g64) {
        int idx = half_track - 2;
        return (idx >= 0 && idx < (int)g64_spd.size() && head_pos < g64_spd[idx].size()) ? g64_spd[idx][head_pos] : 2;
    }
    int t = half_track / 2;
    if (t >= 1  && t <= 17) return 3;
    if (t >= 18 && t <= 24) return 2;
    if (t >= 25 && t <= 30) return 1;
    return 0;
}
// Byte rate of the read shifter = the DRIVE's clock divider (VIA2 PB5/PB6),
// 26/28/30/32 cycles per byte for density 3/2/1/0. Until the drive programs a
// density (standalone GCRDisk use), follow the written speed.
int GCRDisk::cur_cpb() const {
    int s = (density >= 0) ? density : written_speed();
    return 32 - 2 * s;                       // speed 0->32, 1->30, 2->28, 3->26 cyc/byte
}
uint32_t GCRDisk::next_noise() {
    noise_lfsr ^= noise_lfsr << 13;
    noise_lfsr ^= noise_lfsr >> 17;
    noise_lfsr ^= noise_lfsr << 5;
    return noise_lfsr;
}
void GCRDisk::reset_reader() {
    read_shift = 0; read_bits = 0; read_one = false; cur_byte = 0x55;
    read_period = read_countdown = 2 * cur_cpb();
    weak_countdown = 288;
}
bool GCRDisk::sample_bit(bool one) {
    read_shift = ((read_shift << 1) | (one ? 1 : 0)) & 0x3ff;
    if (sync_active()) { read_bits = 0; return false; }
    if (++read_bits < 8) return false;
    read_bits = 0;
    cur_byte = (uint8_t)read_shift;
    return true;
}
bool GCRDisk::tick_surface(bool writing) {
    if (!is_mounted) return false;
    // The existing byte writer lays down one byte per drive-divider interval.
    // Do not target writes using the old recording's read clock: a format may
    // intentionally use a different density. A flux writer is separate work.
    if (writing) {
        // Retain the byte writer's alignment/pacing until bit-level write
        // splices and variable-density track geometry are implemented.
        const int byte_cycles = cur_cpb();
        if (!was_writing) {
            // Opening the gate must not move the disk: start the byte timer
            // from the angle already covered inside the byte under the head.
            cycle_accum = 0;
            if (!cur_track_gcr.empty()) {
                const int period = (track_prefix[head_pos+1]-track_prefix[head_pos])/8;
                cycle_accum = (head_bit*period + media_phase) * byte_cycles / (period*8);
            }
        }
        was_writing = true;
        reset_reader();
        const bool ready = ++cycle_accum >= byte_cycles;
        if (ready) cycle_accum = 0;
        if (cur_track_gcr.empty()) {
            // There is no byte geometry to write, but the spindle keeps moving.
            rotation_clock = (rotation_clock + 16) % track_clocks;
            head_bit = media_phase = 0;
        } else {
            if (ready) head_pos = (head_pos + 1) % cur_track_gcr.size();
            const int period = (track_prefix[head_pos+1]-track_prefix[head_pos])/8;
            // Keep the rounded byte writer's cursor and angular phase in
            // agreement even if the write gate closes before a byte completes.
            const int within = cycle_accum * (period*8) / byte_cycles;
            head_bit = within/period; media_phase = within%period;
            rotation_clock = track_prefix[head_pos]+within;
        }
        return ready;
    }
    if (was_writing) {
        was_writing = false;
        if (speed_dirty && !cur_track_gcr.empty()) {
            // Bytes were recorded at a new density: their cells changed length.
            // Rebuild the track clock map and keep the head where it is.
            const int old_period = (track_prefix[head_pos+1]-track_prefix[head_pos])/8;
            const int covered = head_bit*old_period + media_phase;
            rebuild_track_clocks();
            const int period = (track_prefix[head_pos+1]-track_prefix[head_pos])/8;
            const int within = (int)((int64_t)covered * period / old_period);
            head_bit = within/period; media_phase = within%period;
            rotation_clock = track_prefix[head_pos] + within;
        }
        speed_dirty = false;
        reset_reader();
    }
    bool ready = false;
    // One recorded one represents a flux reversal at the cell midpoint.
    // A reversal recenters the read clock; the next sample is half a selected
    // cell later. Missing reversals shift zeroes at the free-running rate.
    // This preserves bit phase when the selected and recorded densities differ.
    for (int sub = 0; sub < 16; ++sub) {
        const int media_period = 64 - 4 * written_speed();
        const int selected_period = density < 0 ? media_period : 64 - 4 * density;
        if (selected_period != read_period) {
            read_countdown += selected_period - read_period;
            read_period = selected_period;
        }
        ++media_phase;
        bool flux = media_phase == media_period / 2 && !cur_track_gcr.empty()
                    && (cur_track_gcr[head_pos] & (0x80 >> head_bit));
        --read_countdown;
        if (flux) {
            // A clean transition restores amplifier stability. The bounded
            // noise model approximates the analog head, not G64 file data.
            weak_countdown = 288 + (next_noise() & 31); // 18..20 us
        } else if (--weak_countdown <= 0) {
            flux = true;
            weak_countdown = 32 + next_noise() % 369; // further noise: 2..25 us
        }
        if (flux) { read_one = true; read_countdown = read_period / 2; }
        if (read_countdown <= 0) {
            ready = sample_bit(read_one) || ready;
            read_one = false;
            read_countdown = read_period;
        }
        if (media_phase >= media_period) {
            media_phase = 0;
            if (++head_bit == 8) {
                head_bit = 0;
                if (!cur_track_gcr.empty()) head_pos = (head_pos + 1) % cur_track_gcr.size();
            }
        }
        if (++rotation_clock == track_clocks) rotation_clock = 0;
    }
    return ready;
}
bool GCRDisk::sync_active() const {
    return read_shift == 0x3ff;
}
