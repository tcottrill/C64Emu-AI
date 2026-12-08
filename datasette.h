// =============================================================================
// datasette.h - Commodore 1530 Datasette playing a TAP image (read only)
//
// Ported from Pet-GPT's PetTape (petemu/petsrc/pet_tape.h). A TAP v0/v1 file
// records the time between read pulses, not program bytes. On the C64 each
// pulse is one falling edge on CIA1's FLAG pin; the tape moves only while PLAY
// is down and the 6510 port has the motor on.
//
// Pulses are kept in cycles of the clock the tape was captured with and turned
// into C64 cycles while playing, so a PAL tape plays at the right speed on an
// NTSC machine and the video standard can change with a tape attached.
// =============================================================================
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

class Datasette {
public:
    // Reads a TAP image. On failure the tape already attached is kept and
    // error says why.
    bool attach(const std::vector<uint8_t>& file, std::string& error) {
        error.clear();
        auto fail = [&](const char* s) { error = s; return false; };
        if (file.size() < 20 || std::memcmp(file.data(), "C64-TAPE-RAW", 12))
            return fail("Not a TAP image (expected the C64-TAPE-RAW header).");
        const uint8_t version = file[12];
        if (version > 1) return fail("Only TAP versions 0 and 1 are supported (version 2 is a half-wave C16 tape).");
        if (file[13] != 0) return fail("This TAP image was made for a VIC-20, C16/Plus4 or PET, not a C64.");
        static const uint32_t clocks[] = {985248, 1022727, 1022730, 1023440};   // PAL, NTSC, old NTSC, PAL-N
        if (file[14] > 3) return fail("Unknown video standard in the TAP header.");
        const uint32_t clock = clocks[file[14]];
        const uint32_t size = uint32_t(file[16]) | (uint32_t(file[17]) << 8) |
            (uint32_t(file[18]) << 16) | (uint32_t(file[19]) << 24);
        if (!size) return fail("The TAP image is empty.");
        // Some tools leave a few bytes after the data or round the size down;
        // trust the file when the header promises more than there is.
        const size_t end = size <= file.size() - 20 ? 20 + size_t(size) : file.size();
        std::vector<uint32_t> pulses;
        pulses.reserve(end - 20);
        for (size_t p = 20; p < end;) {
            uint32_t cycles = uint32_t(file[p++]) * 8;
            if (!cycles) {
                if (version == 0) cycles = 256 * 8;   // v0 overflow: length not recorded
                else {
                    if (end - p < 3) return fail("The TAP image ends inside a long pulse.");
                    cycles = uint32_t(file[p]) | (uint32_t(file[p + 1]) << 8) | (uint32_t(file[p + 2]) << 16);
                    p += 3;
                    if (!cycles) cycles = 1;
                }
            }
            pulses.push_back(cycles);
        }
        if (pulses.empty()) return fail("The TAP image holds no pulses.");
        pulses_ = std::move(pulses);
        clock_ = clock;
        path_.clear();   // the caller names the file after a successful attach
        rewind();
        return true;
    }

    void play() { if (mounted() && !atEnd()) playing_ = true; }
    void stop() { playing_ = false; }
    void rewind() { stop(); position_ = 0; left_ = 0; }
    void eject() { pulses_.clear(); path_.clear(); rewind(); }

    bool mounted() const { return !pulses_.empty(); }
    bool playing() const { return playing_; }   // the PLAY key is down
    bool atEnd() const { return mounted() && position_ == pulses_.size(); }
    size_t position() const { return position_; }
    size_t pulseCount() const { return pulses_.size(); }
    uint32_t captureClock() const { return clock_; }
    const std::string& path() const { return path_; }
    void setPath(const std::string& path) { path_ = path; }

    // One C64 cycle at machine_hz. True when a pulse ends on this cycle: one
    // falling edge on the read line.
    bool tick(bool motor, uint32_t machine_hz) {
        if (!playing_ || !motor) return false;
        // left_ is in 1 / (clock_ * machine_hz) seconds: a pulse of n capture
        // cycles is n * machine_hz, one C64 cycle is clock_. The remainder
        // carries into the next pulse, so no time is lost to rounding.
        if (left_ <= 0) left_ += int64_t(pulses_[position_]) * machine_hz;
        left_ -= clock_;
        if (left_ > 0) return false;
        if (++position_ == pulses_.size()) { stop(); left_ = 0; }
        return true;
    }

private:
    std::vector<uint32_t> pulses_;   // capture-clock cycles between read pulses
    std::string path_;
    uint32_t clock_ = 985248;
    size_t position_ = 0;
    int64_t left_ = 0;
    bool playing_ = false;
};
