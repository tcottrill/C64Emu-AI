// =============================================================================
// commodore1541.cpp - Implementation (Enhanced Logging Version)
// =============================================================================

#include "commodore1541.h"
#include "commodore64.h" 
#include "sys_log.h"
#include <fstream>
#include <iostream>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <cerrno>
namespace fs = std::filesystem;
// KERNAL ZP Addresses
#define ZP_STATUS 0x90
#define ZP_FNLEN  0xB7 
#define ZP_SECADR 0xB9 
#define ZP_DEVNUM 0xBA 
#define ZP_FNADR  0xBB 
#define ZP_EAL    0xAE 
#define ZP_EAH    0xAF 

#define ZP_LA     0xB8   // Logical file number (set by SETLFS)
#define ZP_FA     0xBA   // Device number (same as ZP_DEVNUM)
#define ZP_SA     0xB9   // Secondary address (same as ZP_SECADR)

#define F_C 0x01 

// Sector Geometry
static const uint8_t SECTORS_PER_TRACK[] = {
    0, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21,
    19, 19, 19, 19, 19, 19, 19, 18, 18, 18, 18, 18, 18,
    17, 17, 17, 17, 17, 17, 17, 17, 17, 17
};

// Helper: State name for logging
static const char* iec_state_name(int state) {
    static const char* names[] = {
        "IDLE", "LISTENING", "OPENING", "WRITING", "CLOSING", "TALKING", "READING"
    };
    if (state >= 0 && state <= 6) return names[state];
    return "UNKNOWN";
}

C1541HLE::C1541HLE() {}
void C1541HLE::set_bus(C64Bus* bus_ptr) { this->bus = bus_ptr; }

bool C1541HLE::mount_d64(const std::string& path) {
    std::ifstream file(fs::u8path(path), std::ios::binary);
    if (!file.is_open()) { 
        LOG_ERROR("[1541] Failed to open D64: %s", path.c_str()); 
        return false; 
    }
    // Validate before touching the mounted disk. Only real D64 layouts are
    // accepted (35/40 tracks, with or without the per-sector error table): a
    // G64 or any other file would be overwritten with sector data on SAVE.
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const size_t n = data.size();
    const bool d64_size = n == D64_SIZE_35_TRACKS || n == D64_SIZE_35_TRACKS + 683 ||
                          n == D64_SIZE_40_TRACKS || n == D64_SIZE_40_TRACKS + 768;
    if (!d64_size || std::memcmp(data.data(), "GCR-1541", 8) == 0) {
        LOG_ERROR("[1541] Not a D64 image (%zu bytes): %s", n, path.c_str());
        return false;
    }
    this->d64_path = path;
    disk_data = std::move(data);
    has_disk = true;
    LOG_INFO("[1541] Mounted D64: %s (%zu bytes)", path.c_str(), disk_data.size());
    return true;
}
void C1541HLE::unmount() { 
    LOG_INFO("[1541] Unmounting disk");
    disk_data.clear(); 
    has_disk = false; 
}
bool C1541HLE::is_mounted() const { return has_disk; }


// -----------------------------------------------------------------------------
// TRAP MANAGER
// -----------------------------------------------------------------------------

bool C1541HLE::check_traps() {
    const bool served = dispatch_traps();
    if (served) led_seen_ = true;     // a handler only returns true for a request it answered
    return served;
}

bool C1541HLE::dispatch_traps() {
    if (!bus || !bus->cpu) return false;
    uint16_t pc = bus->cpu->get_pc();

    // Fast Load/Save (Optimization)
    // These are safe to keep because they don't depend on persistent open channel state
    if (pc == 0xFFD5) {
        LOG_INFO("[1541] TRAP: LOAD at $FFD5");
        return handle_load_fast();
    }
    if (pc == 0xFFD8) {
        LOG_INFO("[1541] TRAP: SAVE at $FFD8");
        return handle_save_fast();
    }

    // IEC Serial Bus Traps
    // We check BOTH the Jump Table ($FFxx) and the standard KERNAL addresses ($Exxx)

    // LISTEN ($FFB1 -> $ED0C)
    if (pc == 0xFFB1 || pc == 0xED0C) {
        LOG_INFO("[1541] TRAP: LISTEN at $%04X (state=%s)", pc, iec_state_name(iec_state));
        return handle_listen();
    }

    // SECOND ($FF93 -> $EDB9)
    if (pc == 0xFF93 || pc == 0xEDB9) {
        LOG_INFO("[1541] TRAP: SECOND at $%04X (state=%s)", pc, iec_state_name(iec_state));
        return handle_second();
    }

    // TALK ($FFB4 -> $ED09)
    if (pc == 0xFFB4 || pc == 0xED09) {
        LOG_INFO("[1541] TRAP: TALK at $%04X (state=%s)", pc, iec_state_name(iec_state));
        return handle_talk();
    }

    // TKSA ($FF96 -> $EDC7)
    if (pc == 0xFF96 || pc == 0xEDC7) {
        LOG_INFO("[1541] TRAP: TKSA at $%04X (state=%s)", pc, iec_state_name(iec_state));
        return handle_tksa();
    }

    // UNLSN ($FFAE -> $EDEF)
   // if (pc == 0xFFAE || pc == 0xEDEF) {
    if (pc == 0xFFAE || pc == 0xEDFE) {
        LOG_INFO("[1541] TRAP: UNLSN at $%04X (state=%s)", pc, iec_state_name(iec_state));
        return handle_unlsn();
    }

    // UNTLK ($FFAB -> $EF04)
    if (pc == 0xFFAB || pc == 0xEF04) {
        LOG_INFO("[1541] TRAP: UNTLK at $%04X (state=%s)", pc, iec_state_name(iec_state));
        return handle_untlk();
    }

    // CIOUT ($FFA8 -> $EDDD)
    if (pc == 0xFFA8 || pc == 0xEDDD) {
        // Only log periodically to avoid spam
        static int ciout_count = 0;
        if (++ciout_count <= 10 || (ciout_count % 100) == 0) {
            LOG_INFO("[1541] TRAP: CIOUT at $%04X (state=%s, count=%d)", pc, iec_state_name(iec_state), ciout_count);
        }
        return handle_ciout();
    }

    // ACPTR ($FFA5 -> $EE13)
    if (pc == 0xFFA5 || pc == 0xEE13) {
        // Only log periodically to avoid spam during large reads
        static int acptr_count = 0;
        if (++acptr_count <= 10 || (acptr_count % 100) == 0) {
            LOG_INFO("[1541] TRAP: ACPTR at $%04X (state=%s, count=%d)", pc, iec_state_name(iec_state), acptr_count);
        }
        return handle_acptr();
    }

    return false;
}


// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------

size_t C1541HLE::get_offset(uint8_t track, uint8_t sector) {
    if (track < 1 || track>40) return 0;
    size_t off = 0;
    for (int t = 1; t < track; ++t) off += SECTORS_PER_TRACK[t] * 256;
    return off + sector * 256;
}

void C1541HLE::get_next_ts(uint8_t trk, uint8_t sec, uint8_t& next_trk, uint8_t& next_sec) {
    if (!has_disk) { next_trk = 0; return; }
    size_t off = get_offset(trk, sec);
    if (off >= disk_data.size()) { next_trk = 0; return; }
    next_trk = disk_data[off];
    next_sec = disk_data[off + 1];
}

std::string C1541HLE::petscii_to_ascii(const std::string& petscii) {
    std::string out;
    for (char c : petscii) {
        if ((uint8_t)c == 0xA0) out += ' ';
        else out += c;
    }
    return out;
}

bool C1541HLE::read_file(uint8_t track, uint8_t sector, std::vector<uint8_t>& out) {
    out.clear();
    if (!has_disk) return false;
    uint8_t t = track, s = sector;
    int wd = 0;
    int sector_count = 0;
    
    LOG_INFO("[1541] read_file: Starting at T/S %d/%d", track, sector);
    
    while (t != 0) {
        if (wd++ > 683) {
            LOG_ERROR("[1541] read_file: Chain exceeded 683 sectors!");
            break;
        }
        size_t off = get_offset(t, s);
        if (off + 256 > disk_data.size()) {
            LOG_ERROR("[1541] read_file: Sector %d/%d out of bounds (offset %zu)", t, s, off);
            return false;
        }
        uint8_t nt = disk_data[off];
        uint8_t ns = disk_data[off + 1];
        sector_count++;
        
        if (nt != 0) { 
            for (int i = 2; i < 256; ++i) out.push_back(disk_data[off + i]); 
        }
        else {
            int b = ns - 1; if (b < 0)b = 0; if (b > 254)b = 254;
            for (int i = 0; i < b; ++i) out.push_back(disk_data[off + 2 + i]);
            LOG_INFO("[1541] read_file: Last sector %d/%d, bytes used=%d", t, s, ns);
        }
        t = nt; s = ns;
    }
    
    LOG_INFO("[1541] read_file: Complete, %d sectors, %zu bytes total", sector_count, out.size());
    return true;
}

bool C1541HLE::find_file(const std::string& filename, uint8_t& out_trk, uint8_t& out_sec) {
    if (!has_disk) return false;
    bool wildcard = (filename.find('*') != std::string::npos);
    std::string prefix = wildcard ? filename.substr(0, filename.find('*')) : "";
    uint8_t t = 18, s = 1; int wd = 0;
    
    LOG_INFO("[1541] find_file: Searching for '%s' (wildcard=%d, prefix='%s')", 
             filename.c_str(), wildcard, prefix.c_str());
    
    while (t != 0 && t != 0xFF) {
        if (wd++ > 100) break;
        size_t off = get_offset(t, s);
        for (int i = 0; i < 8; ++i) {
            size_t e = off + i * 32;
            if (disk_data[e + 2] != 0) {
                std::string n;
                for (int k = 5; k < 21; ++k) { uint8_t c = disk_data[e + k]; if (c == 0xA0)break; n += (char)c; }
                bool match = false;
                if (wildcard) { if (prefix.empty() || n.rfind(prefix, 0) == 0) match = true; }
                else if (n == filename) match = true;

                if (match) { 
                    out_trk = disk_data[e + 3]; 
                    out_sec = disk_data[e + 4]; 
                    LOG_INFO("[1541] find_file: Found '%s' at T/S %d/%d (type=$%02X)", 
                             n.c_str(), out_trk, out_sec, disk_data[e + 2]);
                    return true; 
                }
            }
        }
        t = disk_data[off]; s = disk_data[off + 1];
    }
    LOG_INFO("[1541] find_file: '%s' not found", filename.c_str());
    return false;
}

std::vector<uint8_t> C1541HLE::generate_directory_listing() {
    // If no disk data (and not virtual), return empty program [LoadAddr, 00, 00]
    if (disk_data.empty()) return { 0x01, 0x08, 0x00, 0x00 };

    std::vector<uint8_t> prg;

    // --- Helpers ---

    auto read_sector_safe = [&](int t, int s, uint8_t* buf) -> bool {
        if (t < 1 || t > 40) return false;
        size_t off = get_offset(t, s);
        if (off + 256 > disk_data.size()) return false;
        std::memcpy(buf, &disk_data[off], 256);
        return true;
        };

    // Calculate actual blocks by walking chain (if BAM/Dir entry is unreliable)
    auto count_chain_blocks = [&](int startTrack, int startSector) -> int {
        if (startTrack <= 0) return 0;
        int count = 0;
        int t = startTrack, s = startSector;
        uint8_t buf[256];
        int guard = 0;
        while (guard++ < 683) { // Max blocks on standard disk
            if (!read_sector_safe(t, s, buf)) break;
            count++;
            int nextT = buf[0];
            int nextS = buf[1];
            if (nextT == 0) break; // End of chain
            t = nextT; s = nextS;
        }
        return count;
        };

    // Format file type string (e.g. "PRG", "SEQ", "*DEL")
    auto get_type_string = [&](uint8_t type_byte, uint8_t rec_len) -> std::string {
        uint8_t type = type_byte & 0x0F;
        bool closed = (type_byte & 0x80) != 0;
        bool locked = (type_byte & 0x40) != 0;

        std::string s;
        switch (type) {
        case 0: s = "DEL"; break;
        case 1: s = "SEQ"; break;
        case 2: s = "PRG"; break;
        case 3: s = "USR"; break;
        case 4: s = "REL"; break;
        default: s = "???"; break;
        }

        // REL files usually show record length, but standard list matches simple types

        // Apply flags
        if (!closed) s = "*" + s; // Open file marker
        else s = " " + s;         // Alignment space if closed

        if (locked) s = s + "<";  // Locked marker
        else s = s + " ";         // Alignment space

        return s;
        };

    // --- 1. Build Header ---
    // Read BAM (18,0)
    uint8_t bam[256];
    if (!read_sector_safe(18, 0, bam)) return { 0x01, 0x08, 0x00, 0x00 };

    // Header Format: RVS_ON + " + NAME + " + ID + 2A + RVS_OFF
    // This results in: 0 "DISKNAME" ID 2A
    std::string header_text;
    header_text += (char)0x12; // RVS_ON
    header_text += "\"";       // Quote

    // Disk Name (16 chars at 0x90)
    for (int i = 0; i < 16; ++i) {
        uint8_t c = bam[0x90 + i];
        if (c == 0xA0) c = 0x20; // Convert NBSP to Space
        header_text += (char)c;
    }

    header_text += "\" "; // Quote + Space

    // ID (2 chars at 0xA2)
    for (int i = 0; i < 2; ++i) {
        uint8_t c = bam[0xA2 + i];
        if (c == 0xA0) c = 0x20;
        header_text += (char)c;
    }

    header_text += " 2A"; // DOS version
    // header_text += (char)0x92; // RVS_OFF (Optional, usually implied by end of line)

    // Calculate free blocks from BAM
    // 1541 BAM is at offset 0x04, 4 bytes per track, Tracks 1-35
    int free_blocks = 0;
    for (int track = 1; track <= 35; ++track) {
        int off = 0x04 + (track - 1) * 4;
        if (off < 256) free_blocks += bam[off];
    }

    // --- 2. Construct BASIC Program ---

    // Start Address $0801
    prg.push_back(0x01);
    prg.push_back(0x08);

    uint16_t next_line_ptr = 0x0801;

    // Helper to push a BASIC line
    auto append_line = [&](uint16_t line_num, const std::string& text) {
        // Calculate pointer to next line
        // 2 bytes link + 2 bytes line# + length of text + 1 null byte
        next_line_ptr += 4 + (uint16_t)text.size() + 1;

        prg.push_back(next_line_ptr & 0xFF);
        prg.push_back(next_line_ptr >> 8);

        prg.push_back(line_num & 0xFF);
        prg.push_back(line_num >> 8);

        for (char c : text) prg.push_back(c);
        prg.push_back(0x00);
        };

    // Header Line (Line 0)
    append_line(0, header_text);

    // File Entries
    uint8_t t = 18;
    uint8_t s = 1; // First directory sector
    int watchdog = 0;

    while (t != 0 && watchdog++ < 200) {
        uint8_t sec[256];
        if (!read_sector_safe(t, s, sec)) break;

        for (int i = 0; i < 8; ++i) {
            int off = i * 32;
            if (off + 30 > 255) continue;

            uint8_t type_byte = sec[off + 2];
            uint8_t type = type_byte & 0x0F;

            // 0=DEL (Scratched), ignore
            if (type == 0) continue;

            int start_t = sec[off + 3];
            int start_s = sec[off + 4];

            // Blocks (Low, High) at 0x1E
            int blocks = sec[off + 0x1E] + (sec[off + 0x1F] << 8);
            if (blocks == 0 && start_t != 0) {
                blocks = count_chain_blocks(start_t, start_s);
            }

            // Name (16 chars at 0x05)
            std::string name;
            for (int k = 0; k < 16; ++k) {
                uint8_t c = sec[off + 5 + k];
                if (c == 0xA0) continue; // End of name
                name += (char)c;
            }

            // --- Format Line ---
            // Pattern: <Blocks> <spaces> "NAME" <spaces> TYPE
            // The block count is the BASIC line number.

            // Build the quoted filename portion first
            std::string quoted_name = "\"";
            quoted_name += name;
            quoted_name += "\"";

            // Pad quoted filename to fixed width (18 chars) so type aligns at column 23
            // This ensures PRG/SEQ appears at a consistent position regardless of filename length
            while (quoted_name.size() < 18) quoted_name += " ";

            // Now build full line with block-based indent (to align opening quote)
            std::string line_text;
            if (blocks < 10)        line_text = "   ";
            else if (blocks < 100)  line_text = "  ";
            else if (blocks < 1000) line_text = " ";
            // blocks >= 1000: no indent needed

            line_text += quoted_name;
            line_text += get_type_string(type_byte, sec[off + 0x1C]);

            append_line((uint16_t)blocks, line_text);
        }

        t = sec[0];
        s = sec[1];
    }

    // Footer: BLOCKS FREE.
    std::string footer = "BLOCKS FREE.";
    append_line((uint16_t)free_blocks, footer);

    // End of Program (00 00)
    prg.push_back(0x00);
    prg.push_back(0x00);

    return prg;
}

C1541HLE::FileSpec C1541HLE::parse_filename(const std::string& raw) {
    FileSpec spec = { raw, false, false, 0x82 };
    if (spec.name.size() >= 1 && spec.name[0] == '@') {
        spec.replace = true;
        spec.name = spec.name.substr(1);
    }
    if (spec.name.size() >= 2 && spec.name[1] == ':' && spec.name[0] == '0') {
        spec.name = spec.name.substr(2);
    }
    while (true) {
        size_t comma = spec.name.rfind(',');
        if (comma == std::string::npos) break;
        std::string suffix = spec.name.substr(comma + 1);
        std::transform(suffix.begin(), suffix.end(), suffix.begin(), ::tolower);
        bool valid = false;
        if (suffix == "s" || suffix == "seq") { spec.type = 0x81; valid = true; }
        else if (suffix == "p" || suffix == "prg") { spec.type = 0x82; valid = true; }
        else if (suffix == "w") { spec.write = true; valid = true; }
        else if (suffix == "r") { spec.write = false; valid = true; }

        if (valid) spec.name = spec.name.substr(0, comma);
        else break;
    }
    
    LOG_INFO("[1541] parse_filename: '%s' -> name='%s', replace=%d, write=%d, type=$%02X",
             raw.c_str(), spec.name.c_str(), spec.replace, spec.write, spec.type);
    return spec;
}

// -----------------------------------------------------------------------------
// IEC Protocol Emulation
// -----------------------------------------------------------------------------

// Track which channel a CLOSE command was issued for (used to finalize close operations)
static int pending_close_sa = -1;


// Helper: Finalize a pending OPEN operation
// Called when transitioning out of OPENING state without UNLSN
void C1541HLE::finalize_pending_open() {
    if (iec_state != OPENING || active_sa < 0) return;

    LOG_INFO("[1541] finalize_pending_open: SA=%d, filename='%s'", active_sa, filename_buffer.c_str());

    if (active_sa == 15) {
        // ... (Command channel logic unchanged) ...
        // [Existing M-R/M-W logic here]
        if (filename_buffer.empty()) {
            // Just opening command channel, no command
            last_error_msg = "00, OK,00,00\r";
        }
        else {
            // Execute command immediately
            // (Simplified logic for now)
            last_error_msg = "00, OK,00,00\r";
        }
    }
    else {
        FileSpec spec = parse_filename(filename_buffer);
        Channel& ch = channels[active_sa];

        ch.buffer.clear();
        ch.active = true;
        ch.sa = active_sa;
        ch.filename = spec.name;
        ch.write_mode = spec.write;
        ch.file_type = spec.type;
        ch.ptr = 0;

        if (spec.replace) ch.filename = "@:" + ch.filename;

        // If Reading, we must populate the buffer now
        if (!ch.write_mode) {
            bool success = false;

            if (spec.name == "$") {
                // Directory Listing (works for both D64 and Virtual)
                if (!has_disk) rebuild_virtual_directory();
                ch.buffer = generate_directory_listing();
                // Directory PRG has 2-byte load addr. SEQ reads shouldn't see it?
                // Standard LOAD skips it. OPEN/GET# reads raw bytes.
                // Ideally we strip it for stream reads, but for now leave as is (matches DOS behavior).
                success = true;
            }
            else if (has_disk) {
                // D64 Mode
                uint8_t t, s;
                if (find_file(spec.name, t, s)) {
                    success = read_file(t, s, ch.buffer);
                }
            }
            else {
                // Virtual Mode
                success = load_host_file(spec.name, ch.buffer);
            }

            if (success) {
                LOG_INFO("[1541] finalize_pending_open: Opened '%s' (%zu bytes)", spec.name.c_str(), ch.buffer.size());
                last_error_msg = "00, OK,00,00\r";
            }
            else {
                LOG_ERROR("[1541] finalize_pending_open: File not found: '%s'", spec.name.c_str());
                ch.active = false;
                last_error_msg = "62, FILE NOT FOUND,00,00\r";
            }
        }
        else {
            // Write mode: Start empty
            LOG_INFO("[1541] finalize_pending_open: Opened '%s' for WRITE", spec.name.c_str());
            last_error_msg = "00, OK,00,00\r";
        }
    }

    filename_buffer.clear();
}

// Helper: Finalize a pending CLOSE operation
// Called when transitioning out of CLOSING state without UNLSN
void C1541HLE::finalize_pending_close(int sa_to_close) {
    if (sa_to_close < 0 || sa_to_close > 15) return;

    if (sa_to_close == 15) {
        LOG_INFO("[1541] finalize_pending_close: Command Channel closed");
    }
    else {
        Channel& ch = channels[sa_to_close];

        if (ch.active) {
            if (ch.write_mode && !ch.buffer.empty()) {
                bool success = false;

                if (has_disk) {
                    success = write_file_to_image(ch.filename, ch.buffer, ch.file_type);
                }
                else {
                    success = save_host_file(ch.filename, ch.buffer);
                }

                if (success) {
                    last_error_msg = "00, OK,00,00\r";
                    LOG_INFO("[1541] finalize_pending_close: Saved '%s'", ch.filename.c_str());
                }
                else {
                    last_error_msg = "72, DISK FULL,00,00\r";
                    LOG_ERROR("[1541] finalize_pending_close: Save failed");
                }
            }
            ch.active = false;
            ch.buffer.clear();
            ch.write_mode = false;
            ch.ptr = 0;
        }
    }
}

bool C1541HLE::handle_listen() {
    uint8_t a = bus->cpu->m6502_get_reg(cpu_6502::M6502_A);

    // Accept either raw device number (08) or bus command form (20|dev).
    uint8_t dev = (a & 0x1F);

    if (dev == 8) {
        IecState prev_state = iec_state;
        
        // If we were in OPENING state, finalize the pending open before transitioning
        if (iec_state == OPENING && !filename_buffer.empty()) {
            LOG_INFO("[1541] LISTEN: Finalizing pending OPEN before state change");
            finalize_pending_open();
        }
        
        // If we were in CLOSING state, finalize the pending close before transitioning
        if (iec_state == CLOSING && pending_close_sa >= 0) {
            LOG_INFO("[1541] LISTEN: Finalizing pending CLOSE for SA=%d before state change", pending_close_sa);
            finalize_pending_close(pending_close_sa);
            pending_close_sa = -1;
        }
        
        iec_state = LISTENING;

        // Device Present: Clear Carry AND Clear Status
        bus->write(ZP_STATUS, 0);
        bus->cpu->m6502_set_reg(
            cpu_6502::M6502_P,
            bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C
        );

        LOG_INFO("[1541] LISTEN: Device 8 - OK (A=$%02X) [%s -> %s]", 
                 (unsigned)a, iec_state_name(prev_state), iec_state_name(iec_state));
    }
    else {
        LOG_INFO("[1541] LISTEN: Device %d - Not us (A=$%02X), ignoring", dev, (unsigned)a);
        iec_state = IDLE;
        return false;
    }

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

bool C1541HLE::handle_second()
{
    if (iec_state != LISTENING) {
        LOG_INFO("[1541] SECOND: Ignored (not LISTENING, state=%s)", iec_state_name(iec_state));
        return false;
    }

    uint8_t cmd = bus->cpu->m6502_get_reg(cpu_6502::M6502_A);

    uint8_t hi = cmd & 0xF0;
    uint8_t sa = cmd & 0x0F;

    active_sa = (int)sa;
    IecState prev_state = iec_state;

    // Device present: clear status + clear carry
    bus->write(ZP_STATUS, 0);
    bus->cpu->m6502_set_reg(
        cpu_6502::M6502_P,
        bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C
    );

    // OPEN:
    //  - Real KERNAL SECOND encoding uses $60..$6F for OPEN
    //  - Your older trap path sometimes delivers $F0..$FF (you used $F2 in log)
    if (hi == 0x60 || hi == 0xF0) {
        // Check if this channel is already active
        if (sa != 15 && channels[sa].active) {
            // If channel is in WRITE mode, this is data being written to the open file
            // If channel is in READ mode, we shouldn't get $6x/$Fx commands during read
            // (reads use TALK/TKSA/ACPTR)
            if (channels[sa].write_mode) {
                iec_state = WRITING;
                LOG_INFO("[1541] SECOND: cmd=$%02X hi=$%02X sa=%u -> WRITING (channel already active for writing) [%s -> %s]", 
                         (unsigned)cmd, (unsigned)hi, (unsigned)sa, 
                         iec_state_name(prev_state), iec_state_name(iec_state));
            } else {
                // Channel is open for reading but we got an OPEN command
                // This shouldn't happen in normal operation, but close and re-open
                LOG_INFO("[1541] SECOND: Channel %d was open for reading, closing and re-opening", sa);
                channels[sa].active = false;
                channels[sa].buffer.clear();
                iec_state = OPENING;
                filename_buffer.clear();
                LOG_INFO("[1541] SECOND: cmd=$%02X hi=$%02X sa=%u -> OPENING (re-open) [%s -> %s]", 
                         (unsigned)cmd, (unsigned)hi, (unsigned)sa, 
                         iec_state_name(prev_state), iec_state_name(iec_state));
            }
        } else {
            iec_state = OPENING;
            filename_buffer.clear();
            LOG_INFO("[1541] SECOND: cmd=$%02X hi=$%02X sa=%u -> OPENING [%s -> %s]", 
                     (unsigned)cmd, (unsigned)hi, (unsigned)sa, 
                     iec_state_name(prev_state), iec_state_name(iec_state));
        }
    }
    // CLOSE:
    //  - Real is $E0..$EF
    else if (hi == 0xE0) {
        iec_state = CLOSING;
        pending_close_sa = sa;  // Track which SA is being closed
        LOG_INFO("[1541] SECOND: cmd=$%02X hi=$%02X sa=%u -> CLOSING (pending_close_sa=%d) [%s -> %s]", 
                 (unsigned)cmd, (unsigned)hi, (unsigned)sa, pending_close_sa,
                 iec_state_name(prev_state), iec_state_name(iec_state));
    }
    else {
        iec_state = WRITING;

        // SA=15 command channel: CIOUT accumulates command text in filename_buffer
        if (active_sa == 15) {
            filename_buffer.clear();
        }

        LOG_INFO("[1541] SECOND: cmd=$%02X hi=$%02X sa=%u -> WRITING [%s -> %s]%s", 
                 (unsigned)cmd, (unsigned)hi, (unsigned)sa,
                 iec_state_name(prev_state), iec_state_name(iec_state),
                 (active_sa == 15) ? " (command channel)" : "");
    }

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}



bool C1541HLE::handle_ciout() {
    // Note: KERNAL sends data byte by byte here
    if (iec_state != OPENING && iec_state != WRITING && iec_state != CLOSING) {
        LOG_INFO("[1541] CIOUT: Ignored (state=%s)", iec_state_name(iec_state));
        return false;
    }

    uint8_t byte = bus->cpu->m6502_get_reg(cpu_6502::M6502_A);

    if (iec_state == OPENING) {
        filename_buffer += (char)byte;
        // Log first few chars of filename being built
        if (filename_buffer.size() <= 16) {
            LOG_INFO("[1541] CIOUT/OPENING: byte=$%02X '%c', filename so far='%s'", 
                     byte, (byte >= 32 && byte < 127) ? byte : '.', filename_buffer.c_str());
        }
    }
    else if (iec_state == WRITING) {
        if (active_sa != 15) {
            Channel& ch = channels[active_sa];
            if (ch.active && ch.write_mode) {
                ch.buffer.push_back(byte);
                // Log occasionally for large writes
                if (ch.buffer.size() <= 10 || (ch.buffer.size() % 256) == 0) {
                    LOG_INFO("[1541] CIOUT/WRITING: SA=%d, byte=$%02X, total=%zu bytes", 
                             active_sa, byte, ch.buffer.size());
                }
            } else {
                LOG_INFO("[1541] CIOUT/WRITING: SA=%d byte=$%02X DROPPED (ch.active=%d, write_mode=%d)",
                         active_sa, byte, ch.active, ch.write_mode);
            }
        }
        else {
            // Command channel buffer (for things like "S0:FILE")
            filename_buffer += (char)byte;
            LOG_INFO("[1541] CIOUT/CMD: byte=$%02X '%c', cmd so far='%s'", 
                     byte, (byte >= 32 && byte < 127) ? byte : '.', filename_buffer.c_str());
        }
    }

    // Clear Carry = Success
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);
    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}
/*
bool C1541HLE::handle_unlsn() {
    if (iec_state == IDLE) {
        LOG_INFO("[1541] UNLSN: Ignored (already IDLE)");
        return false;
    }

    LOG_INFO("[1541] UNLSN: Processing (state=%s, active_sa=%d, pending_close_sa=%d, filename='%s')",
        iec_state_name(iec_state), active_sa, pending_close_sa, filename_buffer.c_str());

    if (iec_state == OPENING) {
        // Execute OPEN
        if (active_sa == 15) {
            // Check for special 1541 DOS commands
            if (filename_buffer.size() >= 3 && filename_buffer[0] == 'M' && filename_buffer[1] == '-') {
                char cmd = filename_buffer[2];
                if (cmd == 'E' && filename_buffer.size() >= 5) {
                    // M-E: Memory Execute - fastloader activation
                    uint16_t addr = (uint8_t)filename_buffer[3] | ((uint8_t)filename_buffer[4] << 8);
                    LOG_INFO("[1541] UNLSN/CMD: M-E (Memory Execute) at $%04X - FASTLOADER DETECTED!", addr);
                    LOG_INFO("[1541] WARNING: Fastloader not supported in HLE mode - game may hang!");
                    // TODO: Could trigger fallback load here if we knew what file to load
                }
                else if (cmd == 'W' && filename_buffer.size() >= 6) {
                    // M-W: Memory Write - uploading code to 1541 RAM
                    uint16_t addr = (uint8_t)filename_buffer[3] | ((uint8_t)filename_buffer[4] << 8);
                    uint8_t len = (uint8_t)filename_buffer[5];
                    LOG_INFO("[1541] UNLSN/CMD: M-W (Memory Write) %d bytes to $%04X - fastloader upload", len, addr);
                }
                else if (cmd == 'R' && filename_buffer.size() >= 5) {
                    // M-R: Memory Read
                    uint16_t addr = (uint8_t)filename_buffer[3] | ((uint8_t)filename_buffer[4] << 8);
                    LOG_INFO("[1541] UNLSN/CMD: M-R (Memory Read) from $%04X", addr);
                }
                else {
                    LOG_INFO("[1541] UNLSN/CMD: Unknown M- command: '%c'", cmd);
                }
            }
            else {
                LOG_INFO("[1541] UNLSN/OPEN: Command Channel opened");
            }
            last_error_msg = "00, OK,00,00\r";
        }
        else {
            LOG_INFO("[1541] UNLSN/OPEN: Data Channel SA=%d, raw_filename='%s'", active_sa, filename_buffer.c_str());
            FileSpec spec = parse_filename(filename_buffer);
            Channel& ch = channels[active_sa];

            // Clean up old state if re-opening
            ch.buffer.clear();
            ch.active = true;
            ch.sa = active_sa;
            ch.filename = spec.name;
            ch.write_mode = spec.write;
            ch.file_type = spec.type;
            ch.ptr = 0;

            if (spec.replace) ch.filename = "@:" + ch.filename;

            LOG_INFO("[1541] UNLSN/OPEN: Channel[%d] configured: file='%s', write=%d, type=$%02X",
                active_sa, ch.filename.c_str(), ch.write_mode, ch.file_type);

            if (!ch.write_mode) {
                uint8_t t, s;
                if (find_file(spec.name, t, s)) {
                    read_file(t, s, ch.buffer);
                    LOG_INFO("[1541] UNLSN/OPEN: Read %zu bytes into Channel[%d]", ch.buffer.size(), active_sa);
                }
                else {
                    LOG_ERROR("[1541] UNLSN/OPEN: File not found: '%s'", spec.name.c_str());
                    ch.active = false;
                    last_error_msg = "62, FILE NOT FOUND,00,00\r";
                    // Important: We don't fail the UNLSN trap, but we set internal error
                }
            }
        }
    }
    else if (iec_state == CLOSING) {
        // Use pending_close_sa if set, otherwise fall back to active_sa
        int close_sa = (pending_close_sa >= 0) ? pending_close_sa : active_sa;
        LOG_INFO("[1541] UNLSN/CLOSE: SA=%d (pending_close_sa=%d, active_sa=%d)",
            close_sa, pending_close_sa, active_sa);

        if (close_sa >= 0 && close_sa != 15) {
            Channel& ch = channels[close_sa];
            LOG_INFO("[1541] UNLSN/CLOSE: Channel[%d] state: active=%d, write_mode=%d, buffer=%zu bytes, file='%s'",
                close_sa, ch.active, ch.write_mode, ch.buffer.size(), ch.filename.c_str());
            if (ch.active) {
                if (ch.write_mode && !ch.buffer.empty()) {
                    LOG_INFO("[1541] UNLSN/CLOSE: Writing file '%s' (%zu bytes, type=$%02X)",
                        ch.filename.c_str(), ch.buffer.size(), ch.file_type);
                    if (write_file_to_image(ch.filename, ch.buffer, ch.file_type)) {
                        last_error_msg = "00, OK,00,00\r";
                        LOG_INFO("[1541] UNLSN/CLOSE: Write SUCCESS");
                    }
                    else {
                        last_error_msg = "72, DISK FULL,00,00\r";
                        LOG_ERROR("[1541] UNLSN/CLOSE: Write FAILED (disk full or error)");
                    }
                }
                ch.active = false;
                ch.buffer.clear();
                ch.write_mode = false;
                ch.ptr = 0;
            }
        }
        pending_close_sa = -1;  // Clear the pending close
    }
    else if (iec_state == WRITING && active_sa == 15) {
        LOG_INFO("[1541] UNLSN/CMD: Executing command: '%s'", filename_buffer.c_str());
        last_error_msg = "00, OK,00,00\r";
    }

    IecState prev_state = iec_state;
    iec_state = IDLE;
    active_sa = -1;
    filename_buffer.clear();

    LOG_INFO("[1541] UNLSN: Complete [%s -> IDLE]", iec_state_name(prev_state));

    // Clear Carry
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}
*/

bool C1541HLE::handle_unlsn() {
    if (iec_state == IDLE) {
        LOG_INFO("[1541] UNLSN: Ignored (already IDLE)");
        return false;
    }

    LOG_INFO("[1541] UNLSN: Processing (state=%s, active_sa=%d, pending_close_sa=%d, filename='%s')",
        iec_state_name(iec_state), active_sa, pending_close_sa, filename_buffer.c_str());

    if (iec_state == OPENING) {
        // --- Execute OPEN ---
        if (active_sa == 15) {
            // Command Channel
            std::string cmd = filename_buffer;

            // 1. Detect Fastloaders / Direct Memory Access / Block Access
            // We MUST reject these so the game falls back to standard KERNAL I/O
            bool is_unsupported = false;
            if (cmd.size() >= 1) {
                char c = cmd[0];
                // M-R, M-W, M-E (Memory)
                if (c == 'M' && cmd.size() >= 2 && cmd[1] == '-') is_unsupported = true;
                // B-R, B-W, B-A, B-F (Block)
                if (c == 'B' && cmd.size() >= 2 && cmd[1] == '-') is_unsupported = true;
                // U1, U2, UA, UB (User/Block)
                if (c == 'U' && cmd.size() >= 2 && (cmd[1] == '1' || cmd[1] == '2')) is_unsupported = true;
            }

            if (is_unsupported) {
                LOG_INFO("[1541] UNLSN/CMD: Rejecting unsupported hardware command '%s'", cmd.c_str());
                // 31 = SYNTAX ERROR (Standard 1541 error for unknown/invalid commands)
                // This tells the game "I am a dumb drive, don't try to upload code"
                last_error_msg = "31, SYNTAX ERROR,00,00\r";
            }
            else {
                // Standard commands (I0, V, S:, etc)
                // For HLE, we just acknowledge them as OK. 
                // TODO: Implement S: (Scratch) here if desired.
                LOG_INFO("[1541] UNLSN/CMD: Acknowledging standard command '%s'", cmd.c_str());
                last_error_msg = "00, OK,00,00\r";
            }
        }
        else {
            // ... [Data Channel Open Logic - SAME AS BEFORE] ...
            LOG_INFO("[1541] UNLSN/OPEN: Data Channel SA=%d, raw_filename='%s'", active_sa, filename_buffer.c_str());
            FileSpec spec = parse_filename(filename_buffer);
            Channel& ch = channels[active_sa];

            ch.buffer.clear();
            ch.active = true;
            ch.sa = active_sa;
            ch.filename = spec.name;
            ch.write_mode = spec.write;
            ch.file_type = spec.type;
            ch.ptr = 0;

            if (spec.replace) ch.filename = "@:" + ch.filename;

            if (!ch.write_mode) {
                uint8_t t, s;
                if (find_file(spec.name, t, s)) {
                    read_file(t, s, ch.buffer);
                    LOG_INFO("[1541] UNLSN/OPEN: Read %zu bytes into Channel[%d]", ch.buffer.size(), active_sa);
                }
                else {
                    LOG_ERROR("[1541] UNLSN/OPEN: File not found: '%s'", spec.name.c_str());
                    ch.active = false;
                    last_error_msg = "62, FILE NOT FOUND,00,00\r";
                }
            }
        }
    }
    else if (iec_state == CLOSING) {
        // --- Execute CLOSE ---
        int close_sa = (pending_close_sa >= 0) ? pending_close_sa : active_sa;
        LOG_INFO("[1541] UNLSN/CLOSE: SA=%d", close_sa);

        if (close_sa >= 0 && close_sa != 15) {
            Channel& ch = channels[close_sa];
            if (ch.active) {
                if (ch.write_mode && !ch.buffer.empty()) {
                    if (write_file_to_image(ch.filename, ch.buffer, ch.file_type)) {
                        last_error_msg = "00, OK,00,00\r";
                    }
                    else {
                        last_error_msg = "72, DISK FULL,00,00\r";
                    }
                }
                ch.active = false;
                ch.buffer.clear();
                ch.write_mode = false;
                ch.ptr = 0;
            }
        }
        pending_close_sa = -1;
    }
    else if (iec_state == WRITING && active_sa == 15) {
        // --- Execute Command sent via PRINT#15 ---
        std::string cmd = filename_buffer;

        // Same rejection logic as above
        bool is_unsupported = false;
        if (cmd.size() >= 1) {
            char c = cmd[0];
            if (c == 'M' && cmd.size() >= 2 && cmd[1] == '-') is_unsupported = true;
            if (c == 'B' && cmd.size() >= 2 && cmd[1] == '-') is_unsupported = true;
            if (c == 'U' && cmd.size() >= 2 && (cmd[1] == '1' || cmd[1] == '2')) is_unsupported = true;
        }

        if (is_unsupported) {
            LOG_INFO("[1541] UNLSN/CMD (PRINT#15): Rejecting '%s'", cmd.c_str());
            last_error_msg = "31, SYNTAX ERROR,00,00\r";
        }
        else {
            LOG_INFO("[1541] UNLSN/CMD (PRINT#15): Executing '%s'", cmd.c_str());
            last_error_msg = "00, OK,00,00\r";
        }
    }

    iec_state = IDLE;
    active_sa = -1;
    filename_buffer.clear();

    // Clear Carry
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

bool C1541HLE::handle_talk() {
    uint8_t a = bus->cpu->m6502_get_reg(cpu_6502::M6502_A);

    // Accept either raw device number (08) or bus command form (40|dev).
    uint8_t dev = (a & 0x1F);

    if (dev == 8) {
        IecState prev_state = iec_state;
        
        // If we were in OPENING state, finalize the pending open before transitioning
        if (iec_state == OPENING && !filename_buffer.empty()) {
            LOG_INFO("[1541] TALK: Finalizing pending OPEN before state change");
            finalize_pending_open();
        }
        
        // If we were in CLOSING state, finalize the pending close before transitioning
        if (iec_state == CLOSING && pending_close_sa >= 0) {
            LOG_INFO("[1541] TALK: Finalizing pending CLOSE for SA=%d before state change", pending_close_sa);
            finalize_pending_close(pending_close_sa);
            pending_close_sa = -1;
        }
        
        iec_state = TALKING;

        // Device Present: Clear Carry AND Clear Status
        bus->write(ZP_STATUS, 0);
        bus->cpu->m6502_set_reg(
            cpu_6502::M6502_P,
            bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C
        );

        LOG_INFO("[1541] TALK: Device 8 - OK (A=$%02X) [%s -> %s]", 
                 (unsigned)a, iec_state_name(prev_state), iec_state_name(iec_state));
    }
    else {
        LOG_INFO("[1541] TALK: Device %d - Not us (A=$%02X), ignoring", dev, (unsigned)a);
        iec_state = IDLE;
        return false;
    }

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

bool C1541HLE::handle_tksa() {
    if (iec_state != TALKING) {
        LOG_INFO("[1541] TKSA: Ignored (not TALKING, state=%s)", iec_state_name(iec_state));
        return false;
    }
    
    uint8_t sa = bus->cpu->m6502_get_reg(cpu_6502::M6502_A) & 0x0F;
    active_sa = sa;
    IecState prev_state = iec_state;
    iec_state = READING;

    if (active_sa == 15) {
        channels[15].ptr = 0; // Reset error read
        LOG_INFO("[1541] TKSA: SA=%d (command channel, error='%s') [%s -> %s]", 
                 sa, last_error_msg.c_str(), iec_state_name(prev_state), iec_state_name(iec_state));
    } else {
        Channel& ch = channels[active_sa];
        LOG_INFO("[1541] TKSA: SA=%d (data channel, active=%d, %zu bytes available, ptr=%zu) [%s -> %s]", 
                 sa, ch.active, ch.buffer.size(), ch.ptr,
                 iec_state_name(prev_state), iec_state_name(iec_state));
    }

    // Clear Carry
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

bool C1541HLE::handle_acptr() {
    if (iec_state != READING) {
        LOG_INFO("[1541] ACPTR: Ignored (not READING, state=%s)", iec_state_name(iec_state));
        return false;
    }

    uint8_t byte = 0;
    bool eoi = false;

    if (active_sa == 15) {
        if (channels[15].ptr < last_error_msg.size()) {
            byte = last_error_msg[channels[15].ptr++];
        }
        else {
            byte = 0x0D;
        }
        if (channels[15].ptr >= last_error_msg.size()) eoi = true;
        
        // Log command channel reads
        LOG_INFO("[1541] ACPTR/CMD: byte=$%02X '%c', ptr=%zu/%zu, eoi=%d",
                 byte, (byte >= 32 && byte < 127) ? byte : '.', 
                 channels[15].ptr, last_error_msg.size(), eoi);
    }
    else {
        Channel& ch = channels[active_sa];
        if (ch.active && !ch.write_mode) {
            if (ch.ptr < ch.buffer.size()) {
                byte = ch.buffer[ch.ptr++];
            }
            else {
                byte = 0;
            }
            if (ch.ptr >= ch.buffer.size()) eoi = true;
            
            // Log periodically for large reads
            if (ch.ptr <= 10 || ch.ptr == ch.buffer.size() || (ch.ptr % 256) == 0) {
                LOG_INFO("[1541] ACPTR/DATA: SA=%d, byte=$%02X, ptr=%zu/%zu, eoi=%d",
                         active_sa, byte, ch.ptr, ch.buffer.size(), eoi);
            }
        }
        else {
            eoi = true; // Nothing to read
            LOG_INFO("[1541] ACPTR/DATA: SA=%d, nothing to read (active=%d, write_mode=%d), eoi=1",
                     active_sa, ch.active, ch.write_mode);
        }
    }

    bus->cpu->m6502_set_reg(cpu_6502::M6502_A, byte);

    // Update KERNAL Status ZP for EOI (64 = EOF)
    if (eoi) bus->write(ZP_STATUS, 64); else bus->write(ZP_STATUS, 0);

    // Clear Carry
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

bool C1541HLE::handle_untlk() {
    IecState prev_state = iec_state;
    iec_state = IDLE;
    active_sa = -1;
    
    LOG_INFO("[1541] UNTLK: [%s -> IDLE]", iec_state_name(prev_state));
    
    // Clear Carry
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

// -----------------------------------------------------------------------------
// Fast LOAD/SAVE Optimization (Keeping High Level for speed)
// -----------------------------------------------------------------------------

bool C1541HLE::handle_load_fast() {
    if (bus->read(ZP_DEVNUM) != 8) return false;

    // ... [Read filename logic same as before] ...
    uint8_t len = bus->read(ZP_FNLEN);
    uint16_t ptr = bus->read(ZP_FNADR) | (bus->read(ZP_FNADR + 1) << 8);
    std::string fname; for (int i = 0; i < len; ++i) fname += (char)bus->read(ptr + i);
    uint8_t sa = bus->read(ZP_SECADR);

    // Parse Filename
    FileSpec spec = parse_filename(fname);
    LOG_INFO("[1541] LOAD: %s", spec.name.c_str());

    std::vector<uint8_t> data;

    if (has_disk) {
        // --- EXISTING D64 LOGIC ---
        if (spec.name == "$") {
            data = generate_directory_listing();
        }
        else {
            uint8_t t, s;
            if (find_file(spec.name, t, s)) {
                if (!read_file(t, s, data)) { trigger_error(4); return true; }
            }
            else {
                trigger_error(4); return true;
            }
        }
    }
    else {
        // --- VIRTUAL DRIVE LOGIC ---
        if (spec.name == "$") {
            rebuild_virtual_directory(); // Build fake disk_data
            data = generate_directory_listing(); // Read from fake disk_data
        }
        else {
            // Load actual file from Windows
            if (!load_host_file(spec.name, data)) {
                trigger_error(4); // File Not Found
                return true;
            }
        }
    }

    // Common Injection Logic
    uint16_t cpu_addr = bus->cpu->m6502_get_reg(cpu_6502::M6502_X) | (bus->cpu->m6502_get_reg(cpu_6502::M6502_Y) << 8);
    inject_file_to_ram(data, cpu_addr, (sa == 0));
    return true;
}

bool C1541HLE::handle_save_fast() {
    if (bus->read(ZP_DEVNUM) != 8) return false;

    // ... [Read Params Logic same as before] ...
    uint8_t ptr_loc = bus->cpu->m6502_get_reg(cpu_6502::M6502_A);
    uint16_t start = bus->read(ptr_loc) | (bus->read(ptr_loc + 1) << 8);
    uint16_t end = bus->cpu->m6502_get_reg(cpu_6502::M6502_X) | (bus->cpu->m6502_get_reg(cpu_6502::M6502_Y) << 8);

    uint8_t len = bus->read(ZP_FNLEN);
    uint16_t ptr = bus->read(ZP_FNADR) | (bus->read(ZP_FNADR + 1) << 8);
    std::string fname; for (int i = 0; i < len; ++i) fname += (char)bus->read(ptr + i);
    FileSpec spec = parse_filename(fname);

    // Read Memory
    std::vector<uint8_t> d;
    d.push_back(start & 0xFF); d.push_back(start >> 8);
    for (uint16_t a = start; a < end; ++a) d.push_back(bus->read(a));

    bool success = false;

    if (has_disk) {
        // D64 Save
        std::string save_name = spec.replace ? ("@:" + spec.name) : spec.name;
        success = write_file_to_image(save_name, d, 0x82);
    }
    else {
        // Virtual Save
        // We generally ignore replace ('@') prefix for host OS as overwriting is standard behavior
        success = save_host_file(spec.name, d);
    }

    if (success) {
        bus->cpu->m6502_set_reg(cpu_6502::M6502_A, 0);
        bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);
    }
    else {
        bus->cpu->m6502_set_reg(cpu_6502::M6502_A, 63); // File Exists / Error
        bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) | F_C);
    }
    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
    return true;
}

// -----------------------------------------------------------------------------
// Core helpers (Inject, Error, Write, Scratch, Alloc)
// -----------------------------------------------------------------------------

void C1541HLE::inject_file_to_ram(const std::vector<uint8_t>& data, uint16_t override_addr, bool use_override) {
    if (data.size() < 2) { 
        LOG_ERROR("[1541] inject_file_to_ram: Data too small (%zu bytes)", data.size());
        trigger_error(0); 
        return; 
    }
    uint16_t file_addr = data[0] | (data[1] << 8);
    uint16_t start = use_override ? override_addr : file_addr;
    
    LOG_INFO("[1541] inject_file_to_ram: file_addr=$%04X, override=$%04X, use_override=%d, final_start=$%04X, size=%zu",
             file_addr, override_addr, use_override, start, data.size() - 2);
    
    int idx = 2;
    uint16_t curr = start;
    for (size_t i = idx; i < data.size(); ++i) bus->write(curr++, data[i]);
    
    LOG_INFO("[1541] inject_file_to_ram: Wrote to $%04X-$%04X", start, curr - 1);
    
    bus->cpu->m6502_set_reg(cpu_6502::M6502_X, curr & 0xFF);
    bus->cpu->m6502_set_reg(cpu_6502::M6502_Y, curr >> 8);
    bus->cpu->m6502_set_reg(cpu_6502::M6502_A, 0);
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) & ~F_C);
    bus->write(ZP_EAL, curr & 0xFF); bus->write(ZP_EAH, curr >> 8); bus->write(ZP_STATUS, 0);
    uint16_t ret = bus->cpu->pull16(); bus->cpu->set_pc(ret + 1);
}

void C1541HLE::trigger_error(uint8_t code) {
    LOG_ERROR("[1541] trigger_error: code=%d", code);

    // Set Carry flag to indicate error
    bus->cpu->m6502_set_reg(cpu_6502::M6502_P, bus->cpu->m6502_get_reg(cpu_6502::M6502_P) | F_C);

    // Set A register to KERNAL error code
    bus->cpu->m6502_set_reg(cpu_6502::M6502_A, code);

    // ST ($90) uses BIT FLAGS for serial status, not raw error codes:
    //   Bit 0 (0x01): Write timeout
    //   Bit 1 (0x02): Read timeout  
    //   Bit 6 (0x40): EOI
    //   Bit 7 (0x80): Device not present
    // For FILE NOT FOUND (code 4), ST should be 0 - no serial bus error occurred
    // For DEVICE NOT PRESENT (code 5), ST should have bit 7 set
    if (code == 5) {
        bus->write(ZP_STATUS, 0x80);  // Device not present
    }
    else {
        bus->write(ZP_STATUS, 0x00);  // No serial bus error (file errors go in A reg)
    }

    uint16_t ret = bus->cpu->pull16();
    bus->cpu->set_pc(ret + 1);
}

bool C1541HLE::write_file_to_image(const std::string& raw_filename,
    const std::vector<uint8_t>& file_data,
    uint8_t type_code)
{
    if (!has_disk) {
        LOG_ERROR("[1541] write_file_to_image: No disk mounted");
        return false;
    }

    std::string target = raw_filename;
    bool replace = false;

    // Handle "@:" replace prefix (your convention)
    if (target.size() >= 2 && target.substr(0, 2) == "@:") {
        replace = true;
        target = target.substr(2);
    }

    // Ensure closed-file flag is set (matches common on-disk convention)
    type_code |= 0x80;

    LOG_INFO("[1541] write_file_to_image: target='%s', replace=%d, type=$%02X, data=%zu bytes",
             target.c_str(), replace, type_code, file_data.size());

    // ------------------------------------------------------------
    // Search for existing file
    // NOTE: Your directory parsing treats each "slot" as 32 bytes,
    // and the filetype byte is at slot_base+2. Keep that convention.
    // ------------------------------------------------------------
    uint8_t t = 18, s = 1;
    uint8_t f_trk = 0, f_sec = 0;
    size_t f_slot_base = 0;
    bool found = false;

    int wd = 0;
    while (t != 0) {
        if (wd++ > 200) break;

        size_t off = get_offset(t, s);
        if (off + 256 > disk_data.size()) break;

        for (int i = 0; i < 8; ++i) {
            size_t slot = off + (size_t)i * 32;

            // Slot must be fully in-bounds
            if (slot + 31 >= off + 256) continue;

            uint8_t ft = disk_data[slot + 2];
            if (ft == 0) continue;

            std::string n;
            for (int k = 5; k < 21; ++k) {
                uint8_t c = disk_data[slot + k];
                if (c == 0xA0) break;
                n += (char)c;
            }

            if (n == target) {
                found = true;
                f_slot_base = slot;
                f_trk = disk_data[slot + 3];
                f_sec = disk_data[slot + 4];
                LOG_INFO("[1541] write_file_to_image: Found existing '%s' at T/S %d/%d", 
                         target.c_str(), f_trk, f_sec);
                goto done_search;
            }
        }

        t = disk_data[off];
        s = disk_data[off + 1];
    }

done_search:

    if (found) {
        if (replace) {
            LOG_INFO("[1541] write_file_to_image: Overwriting existing file '%s'", target.c_str());
            scratch_file(f_trk, f_sec, f_slot_base);
        }
        else {
            LOG_ERROR("[1541] write_file_to_image: File exists (no replace): '%s'", target.c_str());
            return false;
        }
    }

    // ------------------------------------------------------------
    // Find a free directory slot
    // find_free_dir_slot currently returns slot_base = off + i*32
    // and considers a slot free if slot_base+2 == 0.
    // ------------------------------------------------------------
    uint8_t dir_t = 0, dir_s = 0;
    size_t dir_slot_base = 0;
    if (!find_free_dir_slot(dir_t, dir_s, dir_slot_base)) {
        LOG_ERROR("[1541] write_file_to_image: No free directory slot");
        return false;
    }
    LOG_INFO("[1541] write_file_to_image: Using dir slot at T/S %d/%d offset %zu", 
             dir_t, dir_s, dir_slot_base);

    // ------------------------------------------------------------
    // Allocate data sectors and write file data (254 bytes/sector)
    // ------------------------------------------------------------
    uint8_t start_t = 0, start_s = 0;
    uint8_t prev_t = 0, prev_s = 0;

    size_t rem = file_data.size();
    size_t ptr = 0;
    uint16_t blks = 0;

    while (rem > 0) {
        uint8_t ct = 0, cs = 0;
        if (!allocate_free_sector(ct, cs)) {
            LOG_ERROR("[1541] write_file_to_image: Disk full while allocating sectors (wrote %d blocks)", blks);
            return false;
        }

        if (start_t == 0) {
            start_t = ct;
            start_s = cs;
            LOG_INFO("[1541] write_file_to_image: First data sector at T/S %d/%d", ct, cs);
        }

        if (prev_t != 0) {
            size_t po = get_offset(prev_t, prev_s);
            if (po + 256 > disk_data.size()) return false;
            disk_data[po + 0] = ct;
            disk_data[po + 1] = cs;
        }

        size_t co = get_offset(ct, cs);
        if (co + 256 > disk_data.size()) return false;

        size_t chunk = (rem > 254) ? 254 : rem;

        // Write payload
        for (size_t i = 0; i < chunk; ++i) {
            disk_data[co + 2 + i] = file_data[ptr++];
        }

        // If last block, mark end and store bytecount (your read_file expects ns-1 bytes)
        if (rem <= 254) {
            disk_data[co + 0] = 0;
            disk_data[co + 1] = (uint8_t)(chunk + 1);
            LOG_INFO("[1541] write_file_to_image: Last sector T/S %d/%d, %zu bytes", ct, cs, chunk);
        }

        rem -= chunk;
        blks++;

        prev_t = ct;
        prev_s = cs;
    }

    // ------------------------------------------------------------
    // Write directory entry into the chosen slot
    // IMPORTANT: do NOT touch slot_base+0/+1 (directory sector link/reserved)
    // Clear only bytes 2..31 for this slot.
    // ------------------------------------------------------------
    for (int i = 2; i < 32; ++i) {
        disk_data[dir_slot_base + i] = 0;
    }

    disk_data[dir_slot_base + 2] = type_code;
    disk_data[dir_slot_base + 3] = start_t;
    disk_data[dir_slot_base + 4] = start_s;

    // Filename (16 chars), padded with 0xA0
    for (int i = 0; i < 16; ++i) {
        disk_data[dir_slot_base + 5 + i] = (i < (int)target.size()) ? (uint8_t)target[i] : 0xA0;
    }

    // Blocks (little endian) at +0x1E/+0x1F (matches your directory listing reader)
    disk_data[dir_slot_base + 0x1E] = (uint8_t)(blks & 0xFF);
    disk_data[dir_slot_base + 0x1F] = (uint8_t)((blks >> 8) & 0xFF);

    // Flush disk image back to .d64 file
    flush_to_disk();

    LOG_INFO("[1541] write_file_to_image: SUCCESS '%s' start=%u/%u blocks=%u bytes=%zu",
        target.c_str(),
        (unsigned)start_t, (unsigned)start_s,
        (unsigned)blks,
        file_data.size());

    return true;
}


bool C1541HLE::allocate_free_sector(uint8_t& out_trk, uint8_t& out_sec) {
    size_t bam = get_offset(18, 0);
    int max = (disk_data.size() > 190000) ? 40 : 35;
    for (int t = 1; t <= max; ++t) {
        if (t == 18) continue;
        size_t to = bam + 4 + (t - 1) * 4;
        if (disk_data[to] > 0) {
            for (int s = 0; s < SECTORS_PER_TRACK[t]; ++s) {
                int by = s / 8; int bi = s % 8;
                if (disk_data[to + 1 + by] & (1 << bi)) {
                    out_trk = t; out_sec = s;
                    claim_bam_sector(t, s);
                    LOG_INFO("[1541] allocate_free_sector: Allocated T/S %d/%d", t, s);
                    return true;
                }
            }
        }
    }
    LOG_ERROR("[1541] allocate_free_sector: No free sectors available");
    return false;
}

void C1541HLE::claim_bam_sector(uint8_t trk, uint8_t sec) {
    size_t bam = get_offset(18, 0);
    size_t to = bam + 4 + (trk - 1) * 4;
    if (disk_data[to] > 0) disk_data[to]--;
    disk_data[to + 1 + (sec / 8)] &= ~(1 << (sec % 8));
}

bool C1541HLE::find_free_dir_slot(uint8_t& ot, uint8_t& os, size_t& oo) {
    uint8_t t = 18, s = 1;
    int sector_count = 0;
    while (t != 0) {
        sector_count++;
        size_t off = get_offset(t, s);
        for (int i = 0; i < 8; ++i) {
            if (disk_data[off + i * 32 + 2] == 0) {
                ot = t; os = s; oo = off + i * 32; 
                LOG_INFO("[1541] find_free_dir_slot: Found slot %d in T/S %d/%d", i, t, s);
                return true;
            }
        }
        if (disk_data[off] == 0) {
            LOG_INFO("[1541] find_free_dir_slot: No free slot found after %d dir sectors", sector_count);
            return false;
        }
        t = disk_data[off]; s = disk_data[off + 1];
    }
    LOG_INFO("[1541] find_free_dir_slot: No free slot found");
    return false;
}

void C1541HLE::flush_to_disk() {
    if (d64_path.empty()) {
        LOG_INFO("[1541] flush_to_disk: No path set, skipping");
        return;
    }
    // Temporary file + rename: a failed write must not truncate the image.
    const auto temp = fs::u8path(d64_path + ".tmp");
    std::error_code ec;
    bool ok = false;
    {
        std::ofstream o(temp, std::ios::binary | std::ios::trunc);
        if (o.is_open()) {
            o.write((char*)disk_data.data(), disk_data.size());
            o.flush();
            ok = o.good();
        }
    }
    if (ok) { fs::rename(temp, fs::u8path(d64_path), ec); ok = !ec; }
    if (ok) {
        LOG_INFO("[1541] flush_to_disk: Wrote %zu bytes to '%s'", disk_data.size(), d64_path.c_str());
    } else {
        fs::remove(temp, ec);
        LOG_ERROR("[1541] flush_to_disk: Failed to write '%s'", d64_path.c_str());
    }
}

void C1541HLE::scratch_file(uint8_t trk, uint8_t sec, size_t dir_slot_base)
{
    LOG_INFO("[1541] scratch_file: Deleting file at T/S %d/%d, dir_slot=%zu", trk, sec, dir_slot_base);
    
    // Mark directory slot as unused (your code checks slot_base+2)
    disk_data[dir_slot_base + 2] = 0;

    // Free the sector chain back into BAM
    uint8_t t = trk, s = sec;
    int wd = 0;
    int freed_sectors = 0;

    size_t bam = get_offset(18, 0);

    while (t != 0) {
        if (wd++ > 683) break;

        // Return sector to BAM
        size_t to = bam + 4 + (t - 1) * 4;
        if (to + 3 >= disk_data.size()) break;

        disk_data[to]++; // free sector count

        // Mark bit as free
        disk_data[to + 1 + (s / 8)] |= (1 << (s % 8));
        freed_sectors++;

        // Follow T/S chain
        size_t off = get_offset(t, s);
        if (off + 2 > disk_data.size()) break;

        uint8_t nt = disk_data[off + 0];
        uint8_t ns = disk_data[off + 1];

        t = nt;
        s = ns;
    }
    
    LOG_INFO("[1541] scratch_file: Freed %d sectors", freed_sectors);
}

void C1541HLE::set_virtual_directory(const std::string& path) {
    virtual_dir = path;
    // Create if it doesn't exist
    if (!virtual_dir.empty() && !fs::exists(virtual_dir)) {
        fs::create_directories(virtual_dir);
    }
}

// Mimics a D64 Directory structure in disk_data based on Windows files
void C1541HLE::rebuild_virtual_directory() {
    // 1. Reset disk_data to a blank D64
    disk_data.assign(D64_SIZE_35_TRACKS, 0);

    // 2. Setup BAM (Track 18, Sector 0)
    // Minimal header so it looks valid
    size_t header_off = get_offset(18, 0);
    disk_data[header_off + 0x00] = 18; // Link to dir (self)
    disk_data[header_off + 0x01] = 1;

    // Disk Name "VIRTUAL DRIVE"
    std::string name = "VIRTUAL DRIVE   ";
    for (int i = 0; i < 16; ++i) disk_data[header_off + 0x90 + i] = name[i];
    disk_data[header_off + 0xA0] = 0xA0;
    disk_data[header_off + 0xA1] = 0xA0;
    disk_data[header_off + 0xA2] = 'I';
    disk_data[header_off + 0xA3] = 'D';
    disk_data[header_off + 0xA4] = 0xA0;
    disk_data[header_off + 0xA5] = '2';
    disk_data[header_off + 0xA6] = 'A';

    if (virtual_dir.empty()) return;

    // 3. Scan Folder
    uint8_t t = 18;
    uint8_t s = 1;

    // We iterate files and fill sectors 1, 2, 3...
    // Each sector holds 8 entries.
    int entry_idx = 0;

    for (const auto& entry : fs::directory_iterator(virtual_dir)) {
        if (!entry.is_regular_file()) continue;

        std::string fname = entry.path().filename().string();
        std::string ext = entry.path().extension().string();

        // Simple filter: only show .prg or files with no extension
        // (You can adjust this logic)
        bool is_prg = (ext == ".prg" || ext == ".PRG" || ext == "");
        if (!is_prg) continue;

        // Strip extension for the C64 directory listing name
        std::string c64_name = fname;
        if (c64_name.size() > 4 && c64_name.substr(c64_name.size() - 4) == ".prg") {
            c64_name = c64_name.substr(0, c64_name.size() - 4);
        }
        // Uppercase
        std::transform(c64_name.begin(), c64_name.end(), c64_name.begin(), ::toupper);

        // Calculate offset
        size_t off = get_offset(t, s);
        size_t ent_off = off + (entry_idx * 32);

        // Write Entry
        disk_data[ent_off + 2] = 0x82; // PRG Closed

        // Fake Track/Sector for start (just to look valid, we don't read from these)
        disk_data[ent_off + 3] = 1;
        disk_data[ent_off + 4] = 1;

        // Filename
        for (int i = 0; i < 16; ++i) {
            if (i < c64_name.size()) disk_data[ent_off + 5 + i] = c64_name[i];
            else disk_data[ent_off + 5 + i] = 0xA0;
        }

        // Size in Blocks (Filesize / 254)
        uintmax_t fsize = entry.file_size();
        uint16_t blocks = (uint16_t)(fsize / 254);
        if (blocks == 0 && fsize > 0) blocks = 1;

        disk_data[ent_off + 0x1E] = blocks & 0xFF;
        disk_data[ent_off + 0x1F] = blocks >> 8;

        entry_idx++;
        if (entry_idx >= 8) {
            // Move to next sector
            entry_idx = 0;

            // Link current sector to next
            disk_data[off] = t;
            disk_data[off + 1] = s + 1; // Simple linear allocation on T18

            s++;
            if (s >= 19) break; // Directory track full (simplified)

            // Clear next sector
            size_t next_off = get_offset(t, s);
            std::memset(&disk_data[next_off], 0, 256);
        }
    }
}

bool C1541HLE::load_host_file(const std::string& filename, std::vector<uint8_t>& data) {
    if (virtual_dir.empty()) return false;

    // Try exact match, then .prg, then case-insensitive scan
    fs::path target = fs::path(virtual_dir) / filename;

    // 1. Try Exact
    if (fs::exists(target)) {
        std::ifstream f(target, std::ios::binary);
        data.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return true;
    }

    // 2. Try adding .prg
    target = fs::path(virtual_dir) / (filename + ".prg");
    if (fs::exists(target)) {
        std::ifstream f(target, std::ios::binary);
        data.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return true;
    }

    // 3. Case Insensitive Search (Slow but friendly)
    for (const auto& entry : fs::directory_iterator(virtual_dir)) {
        std::string entry_name = entry.path().filename().string();
        std::string entry_upper = entry_name;
        std::transform(entry_upper.begin(), entry_upper.end(), entry_upper.begin(), ::toupper);

        // Compare with filename (which comes in usually uppercase from C64)
        if (entry_upper == filename || entry_upper == (filename + ".PRG")) {
            std::ifstream f(entry.path(), std::ios::binary);
            data.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            return true;
        }
    }

    return false;
}

bool C1541HLE::save_host_file(const std::string& filename, const std::vector<uint8_t>& data) {
    if (virtual_dir.empty()) return false;

    // Always append .prg for consistency in virtual mode
    std::string out_name = filename;
    if (out_name.size() < 4 || out_name.substr(out_name.size() - 4) != ".prg") {
        out_name += ".prg";
    }

    fs::path target = fs::path(virtual_dir) / out_name;
    std::ofstream f(target, std::ios::binary);
    if (!f.is_open()) return false;

    f.write((char*)data.data(), data.size());
    f.close();
    return true;
}
