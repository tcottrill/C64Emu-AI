// The datasette: the TAP reader and its timing (no ROMs needed), then, given
// the ROM folder, the real KERNAL loading a generated tape through CIA1 FLAG
// and the 6510 port, on a PAL and an NTSC machine, from a PAL and an NTSC tape.
// Usage: test_tape_load [FOLDER_WITH_ROMS]
#include "microtest.h"
#include "commodore64.h"
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

static std::string g_roms;

static std::vector<uint8_t> tap_header(uint8_t version, uint8_t machine, uint8_t video, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> f(20, 0);
    std::memcpy(f.data(), "C64-TAPE-RAW", 12);
    f[12] = version; f[13] = machine; f[14] = video;
    const uint32_t n = (uint32_t)data.size();
    for (int i = 0; i < 4; ++i) f[16 + i] = (uint8_t)(n >> (8 * i));
    f.insert(f.end(), data.begin(), data.end());
    return f;
}

// --- KERNAL tape format --------------------------------------------------------
// Short, medium and long pulses as TAP bytes (x8 cycles). A bit is a pulse pair:
// 0 = short, medium; 1 = medium, short. Each byte starts with long, medium and
// ends with an odd-parity bit. A block is a countdown ($89..$81 for the first
// copy, $09..$01 for the repeat), the data, the XOR checksum and long, short.
struct TapeWriter {
    enum : uint8_t { S = 0x30, M = 0x42, L = 0x56 };
    std::vector<uint8_t> p;
    void pulses(uint8_t v, int n) { p.insert(p.end(), (size_t)n, v); }
    void bit(bool one) { p.push_back(one ? M : S); p.push_back(one ? S : M); }
    void byte(uint8_t b) {
        p.push_back(L); p.push_back(M);
        int ones = 0;
        for (int i = 0; i < 8; ++i) { bool one = (b >> i) & 1; ones += one; bit(one); }
        bit((ones & 1) == 0);
    }
    void copy(const std::vector<uint8_t>& data, uint8_t countdown) {
        for (uint8_t c = countdown; (c & 0x7F) >= 1; --c) byte(c);
        uint8_t sum = 0;
        for (uint8_t b : data) { byte(b); sum ^= b; }
        byte(sum);
        p.push_back(L); p.push_back(S);
    }
    void block(const std::vector<uint8_t>& data, int leader) {
        pulses(S, leader);
        copy(data, 0x89);
        pulses(S, 0x4F);
        copy(data, 0x09);
        pulses(S, 0x4E);
    }
};

static std::vector<uint8_t> make_program_tape(uint8_t video, uint16_t start, const std::vector<uint8_t>& prog) {
    std::vector<uint8_t> header(192, 0x20);
    const uint16_t end = (uint16_t)(start + prog.size());
    header[0] = 1;   // relocatable program; LOAD with secondary address 1 keeps the header's address
    header[1] = (uint8_t)start; header[2] = (uint8_t)(start >> 8);
    header[3] = (uint8_t)end;   header[4] = (uint8_t)(end >> 8);
    const char* name = "TAPETEST";
    for (int i = 0; name[i]; ++i) header[5 + i] = (uint8_t)name[i];
    TapeWriter w;
    w.block(header, 0x6A00);
    w.pulses(TapeWriter::S, 0x1A00);   // the data block's own leader
    w.block(prog, 0);
    w.pulses(TapeWriter::S, 200);
    return tap_header(1, 0, video, w.p);
}

// --- Reader and timing ---------------------------------------------------------
static void reader_checks() {
    std::string err;
    Datasette t;
    CHECK(!t.attach(std::vector<uint8_t>(30, 0), err) && !err.empty());
    CHECK(!t.attach(tap_header(2, 0, 0, {0x30}), err));            // half-wave v2
    CHECK(!t.attach(tap_header(1, 1, 0, {0x30}), err));            // VIC-20 tape
    CHECK(!t.attach(tap_header(1, 0, 9, {0x30}), err));            // unknown video
    CHECK(!t.attach(tap_header(1, 0, 0, {}), err));                // empty
    CHECK(!t.attach(tap_header(1, 0, 0, {0x00, 0x10}), err));      // truncated long pulse
    CHECK(!t.mounted());

    // v1: a long pulse is 0 plus 24 bits of cycles; v0: 0 is 2048 cycles.
    CHECK(t.attach(tap_header(1, 0, 0, {0x30, 0x00, 0x10, 0x27, 0x00, 0x01}), err));
    CHECK_EQ(t.pulseCount(), 3);
    CHECK(t.attach(tap_header(0, 0, 0, {0x00, 0x30}), err));
    CHECK_EQ(t.pulseCount(), 2);

    // A PAL tape on a PAL machine: pulses end exactly 384 and 10000 cycles apart.
    CHECK(t.attach(tap_header(1, 0, 0, {0x30, 0x00, 0x10, 0x27, 0x00}), err));
    CHECK(!t.tick(true, 985248));                                  // PLAY is still up
    t.play();
    std::vector<int> at;
    for (int c = 1; c <= 20000 && t.playing(); ++c)
        if (t.tick(true, 985248)) at.push_back(c);
    CHECK_EQ(at.size(), 2);
    if (at.size() == 2) { CHECK_EQ(at[0], 384); CHECK_EQ(at[1], 384 + 10000); }
    CHECK(t.atEnd() && !t.playing());

    // The motor off stops the tape; the same PAL tape on an NTSC machine runs
    // 1022727/985248 times as many cycles.
    t.rewind(); t.play();
    for (int c = 0; c < 1000; ++c) CHECK(!t.tick(false, 1022727));
    at.clear();
    for (int c = 1; c <= 20000 && t.playing(); ++c)
        if (t.tick(true, 1022727)) at.push_back(c);
    CHECK_EQ(at.size(), 2);
    if (at.size() == 2) {
        CHECK(at[0] >= 398 && at[0] <= 399);                       // 384 * 1.03804 = 398.6
        CHECK(at[1] >= 10779 && at[1] <= 10781);                   // 10384 * 1.03804 = 10779.0
    }
}

// --- The KERNAL loads a tape ---------------------------------------------------
static bool kernal_load(bool pal_machine, uint8_t tape_video) {
    auto sys = std::make_unique<C64System>();
    sys->basic_path = "basic.901226-01.bin"; sys->kernal_path = "kernal.901227-02.bin";
    sys->chargen_path = "characters.901225-01.bin"; sys->dos1541_path = "dos1541";
    if (!sys->init(g_roms)) { std::printf("cannot boot from %s\n", g_roms.c_str()); return false; }
    sys->set_video_standard(pal_machine);
    sys->set_cpu_cycle_accurate(true);
    std::vector<uint8_t> prog(300);
    for (size_t i = 0; i < prog.size(); ++i) prog[i] = (uint8_t)(i * 7 ^ 0xA5);
    std::string err;
    if (!sys->bus.tape.attach(make_program_tape(tape_video, 0x2000, prog), err)) { std::printf("%s\n", err.c_str()); return false; }
    for (int n = 0; n < 240; ++n) sys->run_frame();

    // Sense: bit 4 of $01 is high with PLAY up and low with it down.
    const bool sense_up = (sys->bus.read(0x0001) & 0x10) != 0;
    sys->bus.tape_play();
    const bool sense_down = (sys->bus.read(0x0001) & 0x10) == 0;
    CHECK(sense_up); CHECK(sense_down);

    const uint8_t code[] = {
        0xa9, 1, 0xa2, 1, 0xa0, 1, 0x20, 0xba, 0xff,   // SETLFS 1,1,1 (tape, header address)
        0xa9, 0, 0x20, 0xbd, 0xff,                     // SETNAM "" (first file)
        0xa9, 0, 0x20, 0xd5, 0xff,                     // LOAD
        0x08, 0x68, 0x85, 0xfe,                        // carry etc. -> $FE
        0xa5, 0x90, 0x85, 0xfd,                        // ST -> $FD
        0xa9, 0xaa, 0x85, 0xfb, 0x4c, 0, 0             // done; spin
    };
    std::memcpy(sys->bus.ram + 0xc000, code, sizeof(code));
    const uint16_t spin = (uint16_t)(0xc000 + sizeof(code) - 3);
    sys->bus.ram[spin + 1] = (uint8_t)spin; sys->bus.ram[spin + 2] = (uint8_t)(spin >> 8);
    sys->bus.ram[0xfb] = 0;
    sys->cpu->set_pc(0xc000);
    int frame = 0, motor_frames = 0;
    while (frame++ < 6000 && sys->bus.ram[0xfb] != 0xaa) {
        sys->run_frame();
        if (sys->bus.tape_active()) ++motor_frames;
    }
    bool ok = sys->bus.ram[0xfb] == 0xaa && !(sys->bus.ram[0xfe] & 1) && (sys->bus.ram[0xfd] & 0xBF) == 0;
    size_t bad = 0;
    for (size_t i = 0; i < prog.size(); ++i) bad += sys->bus.ram[0x2000 + i] != prog[i];
    ok = ok && bad == 0 && sys->bus.ram[0xae] == 0x2C && sys->bus.ram[0xaf] == 0x21;   // end address $212C
    std::printf("%s %s machine, %s tape: frames=%d motor=%d status=%02x flags=%02x wrong bytes=%zu\n",
                ok ? "PASS" : "FAIL", pal_machine ? "PAL" : "NTSC", tape_video ? "NTSC" : "PAL",
                frame, motor_frames, sys->bus.ram[0xfd], sys->bus.ram[0xfe], bad);
    return ok;
}

int main(int argc, char** argv) {
    if (argc > 1) g_roms = argv[1];
    reader_checks();
    if (g_roms.empty()) {
        std::printf("No ROM folder given: the KERNAL tape load is not run.\n");
    } else {
        CHECK(kernal_load(true, 0));
        CHECK(kernal_load(false, 1));
        CHECK(kernal_load(false, 0));
    }
    std::printf("\n%d checks, %d failures\n", g_tests, g_fails);
    return g_fails ? 1 : 0;
}
