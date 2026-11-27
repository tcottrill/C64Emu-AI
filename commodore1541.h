// =============================================================================
// commodore1541.h - High-Level Emulation of C1541 Disk Drive
//
// Hooks into C64 KERNAL routines to simulate disk operations directly in RAM.
// =============================================================================

#ifndef COMMODORE1541_H
#define COMMODORE1541_H

#include <vector>
#include <string>
#include <cstdint>

class C64Bus;

// D64 Geometry Constants
constexpr size_t D64_SIZE_35_TRACKS = 174848;
constexpr size_t D64_SIZE_40_TRACKS = 196608;

class C1541HLE {
public:
    C1541HLE();
    void set_bus(C64Bus* bus_ptr);
    bool mount_d64(const std::string& path);
    void unmount();
    bool is_mounted() const;
    // Set the folder to use when no D64 is mounted (e.g. ".")
    void set_virtual_directory(const std::string& path);

    // Checks PC and traps High-level Load/Save OR Low-level IEC routines
    bool check_traps();

    // True if a serial trap served a request since the last call; clears the flag. The high-level
    // drive has no LED, so this is its "activity" for the status bar light.
    bool take_led_seen() {
        const bool seen = led_seen_;
        led_seen_ = false;
        return seen;
    }

private:
    bool dispatch_traps();      // check_traps without the activity flag
    bool led_seen_ = false;

    C64Bus* bus = nullptr;
    std::vector<uint8_t> disk_data;
    bool has_disk = false;
    std::string d64_path;

    // --- IEC Bus State ---
    enum IecState {
        IDLE,
        LISTENING, // Device addressed to LISTEN
        OPENING,   // Receiving filename
        WRITING,   // Receiving data
        CLOSING,   // Closing channel
        TALKING,   // Device addressed to TALK
        READING    // Sending data
    };

    IecState iec_state = IDLE;
    int active_sa = -1;
    std::string filename_buffer;

    // --- Channel State ---
    struct Channel {
        bool active = false;
        uint8_t sa = 0;           // Secondary Address
        std::string filename;
        std::vector<uint8_t> buffer;
        bool write_mode = false;
        uint8_t file_type = 0x82; // PRG
        size_t ptr = 0;
    };

    Channel channels[16];
    int current_output_sa = -1;
    int current_input_sa = -1;
    std::string last_error_msg = "00, OK,00,00\r";

    // --- Helpers ---
    struct FileSpec {
        std::string name;
        bool replace;
        bool write;
        uint8_t type;
    };
    FileSpec parse_filename(const std::string& raw);
    
    // Finalize a pending OPEN operation when transitioning out of OPENING state
    void finalize_pending_open();
    
    // Finalize a pending CLOSE operation when transitioning out of CLOSING state
    void finalize_pending_close(int sa_to_close);

    // --- Trap Handlers ---
    bool handle_load_fast(); // $FFD5 (Optimization)
    bool handle_save_fast(); // $FFD8 (Optimization)

    // IEC Serial Bus Traps
    bool handle_listen(); // $FFB1
    bool handle_second(); // $FF93
    bool handle_ciout();  // $FFA8
    bool handle_unlsn();  // $FFAE
    bool handle_talk();   // $FFB4
    bool handle_tksa();   // $FF96
    bool handle_acptr();  // $FFA5
    bool handle_untlk();  // $FFAB

    // D64 Logic
    size_t get_offset(uint8_t track, uint8_t sector);
    void get_next_ts(uint8_t trk, uint8_t sec, uint8_t& next_trk, uint8_t& next_sec);
    bool read_file(uint8_t track, uint8_t sector, std::vector<uint8_t>& out_buffer);
    std::vector<uint8_t> generate_directory_listing();
    bool find_file(const std::string& filename, uint8_t& out_track, uint8_t& out_sector);

    void inject_file_to_ram(const std::vector<uint8_t>& data, uint16_t override_addr, bool use_override);
    void trigger_error(uint8_t error_code);
    std::string petscii_to_ascii(const std::string& petscii);

    bool write_file_to_image(const std::string& raw_filename, const std::vector<uint8_t>& file_data, uint8_t type_code);
    void scratch_file(uint8_t trk, uint8_t sec, size_t dir_offset);
    bool allocate_free_sector(uint8_t& out_trk, uint8_t& out_sec);
    void claim_bam_sector(uint8_t trk, uint8_t sec);
    bool find_free_dir_slot(uint8_t& out_trk, uint8_t& out_sec, size_t& out_offset);
    void flush_to_disk();
    // Virtual Drive State
    std::string virtual_dir;

    // Helper to build a fake D64 directory track from host files
    void rebuild_virtual_directory();

    // Helper to load a raw .PRG from host OS
    bool load_host_file(const std::string& filename, std::vector<uint8_t>& data);

    // Helper to save a raw .PRG to host OS
    bool save_host_file(const std::string& filename, const std::vector<uint8_t>& data);
};

#endif // COMMODORE1541_H
