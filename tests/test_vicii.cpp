// VIC-II CPU-visible timing tests. Expected values are the VICE viciisc cycle
// tables (cycle_tab_pal / cycle_tab_ntsc) and vicii_cycle() behavior.
#include "microtest.h"
#include "../VICII.h"
#include <cstring>
#include <set>
#include <vector>

static uint8_t g_ram[65536];
static uint8_t g_chr[4096];
static uint8_t g_col[1024];

struct Rig {
    VIC_II* vic;
    bool irq = false;
    int irq_line = -1, irq_cycle = -1;

    explicit Rig(bool pal) {
        std::memset(g_ram, 0, sizeof(g_ram));
        std::memset(g_chr, 0, sizeof(g_chr));
        std::memset(g_col, 0, sizeof(g_col));
        vic = new VIC_II();                 // frame buffer is large: keep it off the stack
        vic->set_memory(g_ram, g_chr, g_col);
        vic->set_pal(pal);
        vic->set_output_offsets(96, 20);
        vic->reset();
        vic->irq_callback = [this](bool a) {
            if (a && !irq) { irq_line = vic->get_raster(); irq_cycle = vic->get_cycle(); }
            irq = a;
        };
        vic->write(VIC_II::CR1, 0x1B);      // DEN, RSEL, YSCROLL=3
        vic->write(VIC_II::CR2, 0x08);
        vic->write(VIC_II::MEMPTR, 0x14);
    }
    ~Rig() { delete vic; }

    bool step() { return vic->execute_cycle(); }
    int line() const { return vic->get_raster(); }
    int cyc() const { return vic->get_cycle(); }

    void run_to_frame_end() { while (!step()) {} }
    // Stop right after the VIC ran the given cycle (i.e. where the CPU access of
    // that cycle would happen).
    void run_to(int l, int c) { while (!(line() == l && cyc() == c)) step(); }

    // BA-low cycles of one raster line. Starts collecting at cycle 1 of line l.
    std::set<int> ba_cycles(int l) {
        std::set<int> s;
        run_to(l, 1);
        while (line() == l) {
            if (vic->is_ba_low()) s.insert(cyc());
            step();
        }
        return s;
    }
};

static std::set<int> range(int a, int b) { std::set<int> s; for (int i = a; i <= b; ++i) s.insert(i); return s; }

static void test_frame_length() {
    { Rig r(true);  r.run_to_frame_end(); int n = 0; do { n++; } while (!r.step()); CHECK_EQ(n, 312 * 63); }
    { Rig r(false); r.run_to_frame_end(); int n = 0; do { n++; } while (!r.step()); CHECK_EQ(n, 263 * 65); }
}

static void test_badline_ba() {
    Rig r(true);
    r.run_to_frame_end();
    CHECK(r.ba_cycles(0x32).empty());
    CHECK(r.ba_cycles(0x33) == range(12, 54));
    CHECK(r.ba_cycles(0x34).empty());
    CHECK(r.ba_cycles(0xF3) == range(12, 54));   // last bad line
    CHECK(r.ba_cycles(0xFB).empty());            // past $F7: none

    // 25 bad lines per frame
    r.run_to_frame_end();
    int bad = 0, last = -1;
    do { if (r.vic->is_ba_low() && r.line() != last) { bad++; last = r.line(); } } while (!r.step());
    CHECK_EQ(bad, 25);
}

static void test_den_off_no_badlines() {
    Rig r(true);
    r.vic->write(VIC_II::CR1, 0x0B);
    r.run_to_frame_end();
    int ba = 0;
    do { if (r.vic->is_ba_low()) ba++; } while (!r.step());
    CHECK_EQ(ba, 0);
}

static void test_midline_badline() {
    // Forcing YSCROLL to match in the middle of a line starts a bad line at once.
    Rig r(true);
    r.run_to_frame_end();
    r.run_to(0x34, 30);
    r.vic->write(VIC_II::CR1, 0x1C);
    std::set<int> s;
    r.step();
    while (r.line() == 0x34) { if (r.vic->is_ba_low()) s.insert(r.cyc()); r.step(); }
    CHECK(s == range(31, 54));
}

static void test_sprite_ba_pal() {
    Rig r(true);
    r.vic->write(VIC_II::SP0Y, 100);
    r.vic->write(VIC_II::SP3Y, 152);
    r.vic->write(VIC_II::SPENA, 0x09);
    r.run_to_frame_end();
    CHECK(r.ba_cycles(98).empty());
    CHECK(r.ba_cycles(100) == range(55, 59));    // sprite 0: p-access in 58
    CHECK(r.ba_cycles(101) == range(55, 59));
    CHECK(r.ba_cycles(120) == range(55, 59));    // 21st and last DMA line
    CHECK(r.ba_cycles(121).empty());
    CHECK(r.ba_cycles(152) == range(61, 63));    // sprite 3: p-access in cycle 1
    { std::set<int> e = range(61, 63); e.insert(1); e.insert(2); CHECK(r.ba_cycles(154) == e); }
    { std::set<int> e; e.insert(1); e.insert(2); CHECK(r.ba_cycles(173) == e); }
    CHECK(r.ba_cycles(174).empty());
}

static void test_sprite_ba_ntsc() {
    Rig r(false);
    r.vic->write(VIC_II::SP0Y, 100);
    r.vic->write(VIC_II::SP3Y, 152);
    r.vic->write(VIC_II::SPENA, 0x09);
    r.run_to_frame_end();
    CHECK(r.ba_cycles(101) == range(56, 60));    // sprite 0: p-access in 59
    { std::set<int> e = range(62, 65); e.insert(1); CHECK(r.ba_cycles(154) == e); }  // sprite 3: p-access in 65
}

static void test_sprite_display() {
    // Sprite 0, all bits set, white, X=100 Y=100 -> shown on raster lines 101..121.
    Rig r(true);
    g_ram[0x07F8] = 0x80;
    std::memset(&g_ram[0x2000], 0xFF, 63);
    r.vic->write(VIC_II::SP0X, 100);
    r.vic->write(VIC_II::SP0Y, 100);
    r.vic->write(VIC_II::SP0C, 1);
    r.vic->write(VIC_II::SPENA, 0x01);
    r.run_to_frame_end();
    r.run_to_frame_end();
    auto px = [&](int x, int line) { return r.vic->frame_buffer[(line - 20) * C64_SCREEN_WIDTH + (x + 8)]; };
    CHECK(px(100, 100) != 0xFFFFFFFFu);
    CHECK(px(100, 101) == 0xFFFFFFFFu);
    CHECK(px(123, 121) == 0xFFFFFFFFu);
    CHECK(px(124, 121) != 0xFFFFFFFFu);
    CHECK(px(100, 122) != 0xFFFFFFFFu);
}

static void test_raster_irq() {
    Rig r(true);
    r.vic->write(VIC_II::IMR, 0x01);
    r.vic->write(VIC_II::RASTER, 100);
    r.vic->write(VIC_II::IRR, 0x0F);
    r.run_to_frame_end();
    r.vic->write(VIC_II::IRR, 0x0F);
    r.irq_line = -1;
    r.run_to_frame_end();
    CHECK_EQ(r.irq_line, 100);
    CHECK_EQ(r.irq_cycle, 1);

    // Line 0 compares one cycle late.
    r.vic->write(VIC_II::RASTER, 0);
    r.vic->write(VIC_II::IRR, 0x0F);
    r.run_to(10, 5);
    r.vic->write(VIC_II::IRR, 0x0F);
    r.irq_line = -1;
    r.run_to(1, 5);
    CHECK_EQ(r.irq_line, 0);
    CHECK_EQ(r.irq_cycle, 2);

    // Writing the current line fires in the next cycle; only once per match.
    r.vic->write(VIC_II::RASTER, 200);
    r.vic->write(VIC_II::IRR, 0x0F);
    r.run_to(50, 30);
    r.irq_line = -1;
    r.vic->write(VIC_II::RASTER, 50);
    r.step();
    CHECK_EQ(r.irq_line, 50);
    CHECK_EQ(r.irq_cycle, 31);
    r.vic->write(VIC_II::IRR, 0x0F);
    r.step();
    CHECK(!r.irq);
}

static void test_d012_read_timing() {
    // The raster counter must not advance before cycle 1 of the new line.
    Rig r(true);
    r.run_to_frame_end();
    r.run_to(60, 63);
    CHECK_EQ(r.vic->read(VIC_II::RASTER), 60);
    r.step();
    CHECK_EQ(r.cyc(), 1);
    CHECK_EQ(r.vic->read(VIC_II::RASTER), 61);
}

static void sprite_setup(Rig& r, int n, int x, int y) {
    g_ram[0x07F8 + n] = 0x80;
    std::memset(&g_ram[0x2000], 0xFF, 63);
    r.vic->write(VIC_II::SP0X + n * 2, (uint8_t)(x & 0xFF));
    r.vic->write(VIC_II::SP0Y + n * 2, (uint8_t)y);
    r.vic->write(VIC_II::SP0C + n, 1);
}

static void test_collision_under_border() {
    // Both sprites sit entirely in the left border: invisible, but they collide.
    Rig r(true);
    sprite_setup(r, 0, 0, 100);
    sprite_setup(r, 1, 4, 100);
    r.vic->write(VIC_II::SPENA, 0x03);
    r.run_to_frame_end();
    r.vic->read(VIC_II::SSCOL);
    r.run_to_frame_end();
    CHECK_EQ(r.vic->read(VIC_II::SSCOL), 0x03);
    r.step();
    CHECK_EQ(r.vic->read(VIC_II::SSCOL), 0x00);   // cleared by the read, one cycle later

    r.vic->write(VIC_II::SSCOL, 0xFF);            // read-only
    r.vic->write(VIC_II::SDCOL, 0xFF);
    r.step();
    CHECK_EQ(r.vic->read(VIC_II::SSCOL), 0x00);
    CHECK_EQ(r.vic->read(VIC_II::SDCOL), 0x00);
}

static void test_collision_irq_read_order() {
    // Two sprites overlap each other and solid foreground at X=24 on line 51.
    // VICE clears a pending $D01E/$D01F read after drawing, BEFORE checking
    // zero-to-nonzero collision transitions for IRQs. Reading one must not
    // suppress the other source. CPU accesses here follow each VIC cycle.
    for (bool pal : {true, false}) {
        for (int clear_reg : {0, int(VIC_II::SSCOL), int(VIC_II::SDCOL)}) {
            Rig r(pal);
            r.run_to_frame_end();
            std::memset(&g_ram[0x0400], 1, 1000);
            std::memset(&g_chr[8], 0xFF, 8);
            sprite_setup(r, 0, 24, 50);
            sprite_setup(r, 1, 24, 50);
            r.vic->write(VIC_II::SPENA, 3);
            const int irq_mask = clear_reg == VIC_II::SSCOL ? 4 :
                                 clear_reg == VIC_II::SDCOL ? 2 : 6;
            r.vic->write(VIC_II::IMR, uint8_t(irq_mask));
            r.vic->write(VIC_II::IRR, 0x0F);
            r.run_to(51, 17);
            CHECK_EQ(r.vic->read(VIC_II::IRR) & 0x86, 0);
            CHECK(!r.irq);
            if (clear_reg) CHECK_EQ(r.vic->read(uint8_t(clear_reg)), 0);
            r.step(); // draws X=24..31: first collision of both kinds
            const int expected = clear_reg == VIC_II::SSCOL ? 2 :
                                 clear_reg == VIC_II::SDCOL ? 4 : 6;
            CHECK_EQ(r.vic->read(VIC_II::IRR) & 0x86, clear_reg ? expected : 0x86);
            CHECK_EQ(r.irq, clear_reg == 0);
            if (clear_reg) {
                CHECK_EQ(r.irq_line, -1); // not even a transient IRQ callback
                CHECK_EQ(r.vic->read(uint8_t(clear_reg)), 0);
            } else {
                // Clearing collision data must not acknowledge an already
                // latched IRQ. Only $D019 acknowledgement does that.
                CHECK_EQ(r.vic->read(VIC_II::SSCOL), 3);
                r.step();
                CHECK_EQ(r.vic->read(VIC_II::IRR) & 0x86, 0x86);
                CHECK(r.irq);
                r.vic->write(VIC_II::IRR, 6);
                CHECK(!r.irq);
                r.step(); // cleared SSCOL can now latch a fresh collision
                CHECK_EQ(r.vic->read(VIC_II::IRR) & 0x86, 0x84);
                r.vic->write(VIC_II::IRR, 6);
                r.step(); // occupied registers must not retrigger
                CHECK_EQ(r.vic->read(VIC_II::IRR) & 0x86, 0);
                CHECK(!r.irq);
            }
        }
    }
}

static void test_register_read_masks() {
    Rig r(true);
    r.vic->write(VIC_II::CR2, 0x08);     CHECK_EQ(r.vic->read(VIC_II::CR2), 0xC8);
    r.vic->write(VIC_II::MEMPTR, 0x14);  CHECK_EQ(r.vic->read(VIC_II::MEMPTR), 0x15);
    r.vic->write(VIC_II::IMR, 0x01);     CHECK_EQ(r.vic->read(VIC_II::IMR), 0xF1);
    r.vic->write(VIC_II::EC, 0x0E);      CHECK_EQ(r.vic->read(VIC_II::EC), 0xFE);
    r.vic->write(VIC_II::SP7C, 0x25);    CHECK_EQ(r.vic->read(VIC_II::SP7C), 0xF5);
    r.vic->write(0x2F, 0x00);            CHECK_EQ(r.vic->read(0x2F), 0xFF);
    r.vic->write(VIC_II::SP0X, 0x12);    CHECK_EQ(r.vic->read(VIC_II::SP0X), 0x12);
    CHECK_EQ(r.vic->read(VIC_II::IRR) & 0x70, 0x70);
}

static void test_sprite_x_wrap() {
    // PAL X counter runs $000-$1F7: a sprite at $1F0 continues at X=0.
    Rig r(true);
    sprite_setup(r, 0, 0x1F0, 100);
    sprite_setup(r, 1, 30, 100);
    r.vic->write(VIC_II::MSIGX, 0x01);
    r.vic->write(VIC_II::SPENA, 0x03);
    r.run_to_frame_end();
    r.vic->read(VIC_II::SSCOL);
    r.run_to_frame_end();
    CHECK_EQ(r.vic->read(VIC_II::SSCOL), 0x00);   // $1F0+24 wraps to X<16: no overlap with X=30

    r.vic->write(VIC_II::SP1X, 10);
    r.run_to_frame_end();
    r.vic->read(VIC_II::SSCOL);
    r.run_to_frame_end();
    CHECK_EQ(r.vic->read(VIC_II::SSCOL), 0x03);

    // $1F8-$1FF is never reached on PAL: the sprite is not displayed at all.
    r.vic->write(VIC_II::SP0X, 0xFC);
    r.run_to_frame_end();
    r.vic->read(VIC_II::SSCOL);
    r.run_to_frame_end();
    CHECK_EQ(r.vic->read(VIC_II::SSCOL), 0x00);
}

static void test_invalid_mode_black() {
    Rig r(true);
    g_ram[0x0400] = 1;                       // first char cell: all pixels set
    std::memset(&g_chr[8], 0xFF, 8);
    g_col[0] = 7;                            // yellow (the sprite is white)
    r.vic->write(VIC_II::B0C, 6);
    sprite_setup(r, 0, 24, 50);              // covers the first cell from line 51
    r.vic->write(VIC_II::SPDP, 0x01);        // behind foreground
    r.vic->write(VIC_II::SPENA, 0x01);
    auto px = [&](int x, int line) { return r.vic->frame_buffer[(line - 20) * C64_SCREEN_WIDTH + (x + 8)]; };

    r.run_to_frame_end(); r.run_to_frame_end();
    CHECK(px(24, 51) == C64_PALETTE[7]);     // valid mode: char in front of the sprite

    r.vic->write(VIC_II::CR1, 0x5B);         // ECM + MCM: invalid
    r.vic->write(VIC_II::CR2, 0x18);
    r.run_to_frame_end();
    r.vic->read(VIC_II::SDCOL);
    r.run_to_frame_end();
    CHECK(px(24, 51) == 0xFF000000u);        // black, and still foreground over the sprite
    CHECK_EQ(r.vic->read(VIC_II::SDCOL), 0x01);
}

static void test_side_border() {
    // Border red, background blue, blank screen. X is in sprite coordinates.
    const uint32_t BORDER = C64_PALETTE[2], PAPER = C64_PALETTE[6];
    const int line = 100;
    for (bool pal : {true, false}) {
        auto setup = [&](Rig& r, uint8_t cr2) {
            r.vic->write(VIC_II::EC, 2);
            r.vic->write(VIC_II::B0C, 6);
            r.vic->write(VIC_II::CR2, cr2);
            r.run_to_frame_end();
        };
        auto px = [&](Rig& r, int x, int l) { return r.vic->frame_buffer[(l - 20) * C64_SCREEN_WIDTH + (x + 8)]; };

        // Static edges: 40 columns X=24..343, 38 columns X=31..334.
        {
            Rig r(pal); setup(r, 0x08); r.run_to_frame_end();
            CHECK(px(r, 23, line) == BORDER);  CHECK(px(r, 24, line) == PAPER);
            CHECK(px(r, 343, line) == PAPER);  CHECK(px(r, 344, line) == BORDER);
        }
        {
            Rig r(pal); setup(r, 0x00); r.run_to_frame_end();
            CHECK(px(r, 30, line) == BORDER);  CHECK(px(r, 31, line) == PAPER);
            CHECK(px(r, 334, line) == PAPER);  CHECK(px(r, 335, line) == BORDER);
        }
        // Opening the right border: CSEL 1->0 written in cycle 56 comes after
        // the 38-column check of that cycle and before the 40-column check of
        // cycle 57, so neither closes the border (VICE check_hborder).
        {
            Rig r(pal); setup(r, 0x08);
            r.run_to(line, 56); r.vic->write(VIC_II::CR2, 0x00);
            r.run_to(line, 58); r.vic->write(VIC_II::CR2, 0x08);
            r.run_to_frame_end();
            CHECK(px(r, 343, line) == PAPER);
            CHECK(px(r, 344, line) == PAPER);
            CHECK(px(r, 360, line) == PAPER);
            CHECK(px(r, 10, line + 1) == PAPER);     // still open at the start of the next line
            CHECK(px(r, 344, line + 1) == BORDER);   // and closed again by that line's check
        }
        // One cycle later is too late: the check of cycle 57 has already seen
        // CSEL=1 when the CPU writes in cycle 57, and the border closes.
        {
            Rig r(pal); setup(r, 0x08);
            r.run_to(line, 57); r.vic->write(VIC_II::CR2, 0x00);
            r.run_to(line, 59); r.vic->write(VIC_II::CR2, 0x08);
            r.run_to_frame_end();
            CHECK(px(r, 343, line) == PAPER);
            CHECK(px(r, 344, line) == BORDER);
            CHECK(px(r, 360, line) == BORDER);
        }
        // Left side: a CSEL 1->0 write in cycle 17 is also too late for that
        // cycle's check, so the border still opens at X=24.
        {
            Rig r(pal); setup(r, 0x08);
            r.run_to(line, 17); r.vic->write(VIC_II::CR2, 0x00);
            r.run_to(line, 20); r.vic->write(VIC_II::CR2, 0x08);
            r.run_to_frame_end();
            CHECK(px(r, 23, line) == BORDER);
            CHECK(px(r, 24, line) == PAPER);
        }
    }
}

static void test_gfx_alignment() {
    // First char cell all set, yellow on blue: X=24..31 on line 51; XSCROLL moves it.
    Rig r(true);
    g_ram[0x0400] = 1;
    std::memset(&g_chr[8], 0xFF, 8);
    g_col[0] = 7;
    r.vic->write(VIC_II::B0C, 6);
    auto px = [&](int x, int line) { return r.vic->frame_buffer[(line - 20) * C64_SCREEN_WIDTH + (x + 8)]; };
    r.run_to_frame_end(); r.run_to_frame_end();
    CHECK(px(24, 51) == C64_PALETTE[7]);
    CHECK(px(31, 58) == C64_PALETTE[7]);
    CHECK(px(32, 51) == C64_PALETTE[6]);
    CHECK(px(24, 59) == C64_PALETTE[6]);

    r.vic->write(VIC_II::CR2, 0x0B);         // XSCROLL=3
    r.run_to_frame_end(); r.run_to_frame_end();
    CHECK(px(26, 51) == C64_PALETTE[6]);
    CHECK(px(27, 51) == C64_PALETTE[7]);
    CHECK(px(34, 51) == C64_PALETTE[7]);
    CHECK(px(35, 51) == C64_PALETTE[6]);

    // Last column: cell 39 ends at X=343, border from 344.
    r.vic->write(VIC_II::CR2, 0x08);
    r.vic->write(VIC_II::EC, 2);
    g_ram[0x0400 + 39] = 1;
    g_col[39] = 7;
    r.run_to_frame_end(); r.run_to_frame_end();
    CHECK(px(336, 51) == C64_PALETTE[7]);
    CHECK(px(343, 51) == C64_PALETTE[7]);
    CHECK(px(344, 51) == C64_PALETTE[2]);
    CHECK(px(23, 51) == C64_PALETTE[2]);
}

static void test_sprite_x_expand_and_mc() {
    // X-expanded sprite is 48 wide; multicolor pairs use $D025/own/$D026.
    Rig r(true);
    sprite_setup(r, 0, 100, 100);
    r.vic->write(VIC_II::SPXEX, 0x01);
    r.vic->write(VIC_II::SPENA, 0x01);
    auto px = [&](int x, int line) { return r.vic->frame_buffer[(line - 20) * C64_SCREEN_WIDTH + (x + 8)]; };
    r.run_to_frame_end(); r.run_to_frame_end();
    CHECK(px(100, 110) == C64_PALETTE[1]);
    CHECK(px(147, 110) == C64_PALETTE[1]);
    CHECK(px(148, 110) != C64_PALETTE[1]);

    r.vic->write(VIC_II::SPXEX, 0x00);
    r.vic->write(VIC_II::SPMC, 0x01);
    r.vic->write(VIC_II::SPMC0, 5);
    r.vic->write(VIC_II::SPMC1, 4);
    std::memset(&g_ram[0x2000], 0x6C, 63);   // pairs 01 10 11 00
    r.run_to_frame_end(); r.run_to_frame_end();
    CHECK(px(100, 110) == C64_PALETTE[5]);
    CHECK(px(101, 110) == C64_PALETTE[5]);
    CHECK(px(102, 110) == C64_PALETTE[1]);
    CHECK(px(104, 110) == C64_PALETTE[4]);
    CHECK(px(106, 110) == C64_PALETTE[0]);   // transparent -> background (black)
}

static void test_color_latency() {
    // $D021 written in cycle 20 of line 60: pixel 0 of that cycle's group keeps
    // the old color, pixels 1-7 get the new one. Cycle 20 covers X 48..55 in
    // the display window (group of cycle N = X (N-14)*8 .. +7).
    Rig r(true);
    r.vic->write(VIC_II::B0C, 6);
    auto px = [&](int x, int line) { return r.vic->frame_buffer[(line - 20) * C64_SCREEN_WIDTH + (x + 8)]; };
    r.run_to_frame_end();
    r.run_to(60, 20);
    r.vic->write(VIC_II::B0C, 2);
    r.run_to(60, 40);
    CHECK(px(47, 60) == C64_PALETTE[6]);
    CHECK(px(48, 60) == C64_PALETTE[6]);
    CHECK(px(49, 60) == C64_PALETTE[2]);
    CHECK(px(55, 60) == C64_PALETTE[2]);
    CHECK(px(56, 60) == C64_PALETTE[2]);

    // Same for the border color, in the left border.
    r.vic->write(VIC_II::EC, 0);
    r.run_to(80, 15);
    r.vic->write(VIC_II::EC, 5);
    r.run_to(80, 40);
    CHECK(px(8, 80) == C64_PALETTE[0]);
    CHECK(px(9, 80) == C64_PALETTE[5]);
}

static void test_bmm_fetch_latency() {
    // Clearing BMM in cycle N: the g-fetch of cycle N+1 still uses the bitmap
    // address, and because that fetch moves from RAM to the character ROM the
    // low address byte stays the bitmap one (6569/6567 quirk). Cycle N+2 is text.
    // Line 51 = row 0 / rc 0. Bitmap at $0000 (MEMPTR $14), charset ROM $1000.
    Rig r(true);
    for (int i = 0; i < 40; ++i) { g_ram[0x0400 + i] = 1; g_col[i] = 7; }
    std::memset(&g_chr[8], 0xFF, 8);         // char 1: all set
    g_chr[0x78] = 0x0F;                      // char 15 row 0: right half (quirk address $1078)
    g_ram[0x70] = 0xFF;                      // bitmap column 14 row 0
    g_ram[0x78] = 0xF0;                      // bitmap column 15 row 0: left half
    r.vic->write(VIC_II::CR1, 0x3B);         // BMM on
    auto px = [&](int x, int line) { return r.vic->frame_buffer[(line - 20) * C64_SCREEN_WIDTH + (x + 8)]; };
    r.run_to_frame_end();
    r.run_to(51, 30);                        // g-fetch of column 14 done
    r.vic->write(VIC_II::CR1, 0x1B);         // BMM off
    r.run_to(51, 50);
    CHECK(px(136, 51) == C64_PALETTE[7]);    // column 14: bitmap $FF, shown as text foreground
    CHECK(px(144, 51) == C64_PALETTE[0]);    // column 15: quirk data $0F, not bitmap $F0
    CHECK(px(151, 51) == C64_PALETTE[7]);
    CHECK(px(152, 51) == C64_PALETTE[7]);    // column 16: text, char 1
}

static void run_all() {
    test_color_latency();
    test_bmm_fetch_latency();
    test_gfx_alignment();
    test_sprite_x_expand_and_mc();
    test_register_read_masks();
    test_collision_under_border();
    test_collision_irq_read_order();
    test_sprite_x_wrap();
    test_invalid_mode_black();
    test_side_border();
    test_frame_length();
    test_badline_ba();
    test_den_off_no_badlines();
    test_midline_badline();
    test_sprite_ba_pal();
    test_sprite_ba_ntsc();
    test_sprite_display();
    test_raster_irq();
    test_d012_read_timing();
}
TEST_MAIN()
