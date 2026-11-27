// Group Code Recording (GCR) disk surface for the low-level 1541.
#pragma once
#include <cstdint>
#include <vector>
#include <string>
class GCRDisk {
public:
    // 4-bit nibble -> 5-bit GCR code (standard 1541 table).
    static const uint8_t GCR_ENCODE[16];
    static void encode4(const uint8_t in[4], uint8_t out[5]);   // 4 data -> 5 GCR
    static bool decode5(const uint8_t in[5], uint8_t out[4]);   // 5 GCR -> 4 data; false on bad code

    bool mount_d64(const std::string& path);
    void unmount();
    bool mounted() const { return is_mounted; }
    uint8_t cur_id1() const { return id1; }   // disk ID stamped into regenerated headers
    uint8_t cur_id2() const { return id2; }
    // Per-sector FDC error code from a .d64 with appended error info (1 = OK).
    // Codes: 2=header not found(20) 3=no sync(21) 4=no data block(22)
    //        5=data checksum(23) 9=header checksum(27) $B=disk ID mismatch(29)
    bool    has_error_info() const { return !error_info.empty(); }
    uint8_t sector_error(int track, int sector) const;
    static int sectors_per_track(int track);            // 1-based track
    static size_t d64_offset(int track, int sector);    // byte offset in image
    bool read_sector(int track, int sector, uint8_t out[256]) const;
    std::vector<uint8_t> build_track_gcr(int track);     // GCR bytes for whole track

    // --- Head / rotation model (Task C) -------------------------------------
    void set_track(int track);            // 1-based; positions head and builds GCR
    void step(int dir);                   // +1 / -1 half-track (stepper motor)
    // Drive read-clock divider, independent of media advancement.
    void set_density(int d) { density = d & 3; }
    int  current_track() const { return half_track / 2; }
    static int cycles_per_byte(int track);     // drive cycles between GCR bytes
    static int track_capacity(int track);      // raw GCR bytes/track so 1 rev = ~200000 cycles (300 rpm)
    bool tick_surface(bool writing = false); // 16 reference clocks (1 drive cycle); byte-ready event
    uint8_t current_byte() const { return cur_byte; }
    bool sync_active() const;             // ten consecutive sampled one bits; independent of byte alignment

    // --- Write-back (SAVE) ---
    void write_byte_at_head(uint8_t b);   // overwrite the GCR byte just passed under the head
    void flush_track();                   // decode the (dirty) current track back into the image
    bool flush_to_file();                 // write the image back to the host .d64 (if changed)
    bool dirty() const { return track_dirty || image_dirty; }
private:
    void rebuild_current_track(bool preserve_phase = true);
    void rebuild_track_clocks();             // track_prefix / track_clocks from the per-byte speed zones
    void store_g64_speed(int idx);           // write a track's speed zones into g64_image
    bool speed_dirty = false;                // zones changed since track_prefix was built
    bool speed_unsaved = false;              // zones changed since they were stored in g64_image
    bool decode_track_to_image(int track);   // GCR track -> sectors (inverse of build)
    bool load_g64(const std::vector<uint8_t>& data);   // parse a .g64 raw-GCR image
    int  cur_cpb() const;                    // drive cycles per GCR byte for the current (half-)track
    void reset_reader();
    bool sample_bit(bool one);
    uint32_t next_noise();
    std::vector<uint8_t> image;
    std::vector<uint8_t> error_info;     // FDC error code per absolute sector (empty = no error info)
    std::string image_path;              // host file, for flushing writes back
    bool is_mounted = false;
    bool track_dirty = false;            // cur_track_gcr has unflushed writes
    bool image_dirty = false;            // image has unflushed sectors
    uint8_t id1 = 0, id2 = 0;
    int  max_track = 35;                  // 35 for a standard .d64, 40 for a 40-track image
    int  half_track = 36;                 // 18*2 (start over the directory track)
    int  cur_track_num = 18;             // track that cur_track_gcr currently holds
    uint8_t last_hdr_sec = 0;            // sector from the most recent header (for the next data block)
    int  density = -1;                   // drive divider 0-3; -1 = not driven (standalone
                                         // GCRDisk use, e.g. tests): follow the written speed
    int  written_speed() const;          // speed zone of the flux under the head (0-3)
    uint32_t noise_lfsr = 0x2545F491;    // reproducible read-amplifier noise; evolves across revolutions
    std::vector<uint8_t> cur_track_gcr;
    std::vector<uint32_t> track_prefix;     // cumulative 16 MHz clocks at each byte boundary
    uint32_t track_clocks = 3200000, rotation_clock = 0;
    // --- .g64 raw-GCR image (per half-track, index = half_track-2) ---
    bool g64 = false;
    std::vector<std::vector<uint8_t>> g64_track;   // raw GCR for each half-track (empty = unformatted)
    std::vector<std::vector<uint8_t>> g64_spd;    // expanded speed zone per byte
    std::vector<uint32_t> g64_offsets;           // original track data locations
    std::vector<uint8_t> g64_image;              // preserve headers/maps/unused data on writes
    int  cur_ht = 36;                              // half-track currently held in cur_track_gcr
    size_t head_pos = 0;
    int  cycle_accum = 0;
    int head_bit = 0;                       // MSB-first bit within head_pos
    int media_phase = 0;                    // 16 MHz clocks into this recorded bit cell
    int read_period = 56, read_countdown = 56;
    int weak_countdown = 288;               // clocks before noise may produce a transition
    bool read_one = false, was_writing = false;
    uint16_t read_shift = 0;                 // last ten sampled bits (SYNC detector)
    int read_bits = 0;                      // byte counter held reset by SYNC
    uint8_t cur_byte = 0x55;
};
