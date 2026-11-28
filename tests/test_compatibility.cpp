#include "microtest.h"
#include "commodore64.h"
#include <cstring>
#include <memory>
#include <cstdio>
#include <fstream>
#include <vector>

static void keyboard_scanning() {
    auto bus = std::make_unique<C64Bus>();
    for (int key = 0; key < 64; ++key) {
        bus->keyboard.reset();
        bus->keyboard.key_down((uint8_t)key);
        bus->write(0xdc02, 0xff); bus->write(0xdc03, 0);
        bus->write(0xdc00, (uint8_t)~(1 << (key >> 3)));
        CHECK_EQ(bus->read(0xdc01), (uint8_t)~(1 << (key & 7)));
        bus->write(0xdc02, 0); bus->write(0xdc03, 0xff);
        bus->write(0xdc01, (uint8_t)~(1 << (key & 7)));
        CHECK_EQ(bus->read(0xdc00), (uint8_t)~(1 << (key >> 3)));
        bus->keyboard.key_up((uint8_t)key);
        CHECK_EQ(bus->read(0xdc00), 0xff);
    }
    // Floating inputs release; joystick lows propagate through held keys.
    bus->write(0xdc02, 0); bus->write(0xdc03, 0);
    bus->keyboard.key_down(0);
    CHECK_EQ(bus->read(0xdc00), 0xff);
    CHECK_EQ(bus->read(0xdc01), 0xff);
    bus->joystick1.set_button(C64Joystick::JOY_UP, true);
    CHECK_EQ(bus->read(0xdc00), 0xfe);
    bus->joystick1.reset();
    bus->joystick2.set_button(C64Joystick::JOY_UP, true);
    CHECK_EQ(bus->read(0xdc01), 0xfe);
    bus->joystick2.reset();
    CHECK_EQ(bus->read(0xdc01), 0xff);
    // A timer output enabled on PB6 drives the pin: a held key in that column
    // on a selected row must not pull it low. Starting the timer in toggle
    // mode sets the output high; the long latch keeps it from underflowing.
    bus->write(0xdc04, 0xff); bus->write(0xdc05, 0xff);
    bus->write(0xdc0e, 0x07);                       // start, PB6 on, toggle
    bus->write(0xdc02, 0xff); bus->write(0xdc03, 0);
    bus->write(0xdc00, 0xfe);                       // select row 0
    bus->keyboard.reset();
    bus->keyboard.key_down(6);                      // row 0, column 6
    CHECK_EQ(bus->read(0xdc01), 0xff);
    bus->keyboard.key_down(5);                      // column 5 still reads low
    CHECK_EQ(bus->read(0xdc01), 0xdf);
    bus->keyboard.reset();
    bus->write(0xdc0e, 0);
    // Port B drives a high output harder than one port A output can sink it:
    // with both ports as outputs, a single key does not pull the column low,
    // but two low rows on the same column do (VICE testprogs/CIA/ciaports).
    bus->write(0xdc02, 0xff); bus->write(0xdc03, 0xff);
    bus->write(0xdc00, 0xfe); bus->write(0xdc01, 0xff);
    bus->keyboard.key_down(3);                      // row 0, column 3
    CHECK_EQ(bus->read(0xdc01), 0xff);
    bus->write(0xdc00, 0xfc);                       // rows 0 and 1 low
    bus->keyboard.key_down(8 + 3);                  // row 1, column 3
    CHECK_EQ(bus->read(0xdc01), 0xf7);
    // A column held high does not pass a low on to other rows either.
    bus->write(0xdc02, 0x01); bus->write(0xdc00, 0xfe);   // only row 0 driven
    CHECK_EQ(bus->read(0xdc00), 0xfe);
    bus->keyboard.reset();
    bus->write(0xdc02, 0xff); bus->write(0xdc03, 0);
}

static void restore_shares_the_nmi_line() {
    // RESTORE and CIA2 pull the same /NMI line, and the CPU acts on the falling
    // edge. RESTORE alone gives one NMI; while CIA2 already holds the line low
    // it gives none.
    auto sys = std::make_unique<C64System>();
    auto& bus = sys->bus;
    std::memset(bus.kernal_rom, 0xea, sizeof(bus.kernal_rom));     // NOPs
    bus.kernal_rom[0x1ffa] = 0x00; bus.kernal_rom[0x1ffb] = 0xf0;  // NMI   -> $F000
    bus.kernal_rom[0x1ffc] = 0x00; bus.kernal_rom[0x1ffd] = 0xe0;  // RESET -> $E000
    bus.kernal_rom[0x1000] = 0x4c; bus.kernal_rom[0x1001] = 0x00; bus.kernal_rom[0x1002] = 0xf0; // $F000: JMP $F000
    bus.kernal_rom[0x0000] = 0x4c; bus.kernal_rom[0x0001] = 0x00; bus.kernal_rom[0x0002] = 0xe0; // $E000: JMP $E000
    sys->reset();
    auto run = [&](int steps) { for (int i = 0; i < steps; ++i) sys->cpu->step6502(); };
    run(20);
    CHECK_EQ(sys->cpu->get_pc() & 0xf000, 0xe000);
    bus.press_restore();
    run(20);
    CHECK_EQ(sys->cpu->get_pc() & 0xf000, 0xf000);      // NMI taken

    sys->reset();
    run(20);
    CHECK_EQ(sys->cpu->get_pc() & 0xf000, 0xe000);
    bus.cia2_nmi = true; bus.update_cpu_nmi();          // CIA2 pulls the line low
    run(20);
    CHECK_EQ(sys->cpu->get_pc() & 0xf000, 0xf000);
    sys->cpu->set_pc(0xe000);                           // back out of the handler
    bus.press_restore();                                // no new edge: no NMI
    run(20);
    CHECK_EQ(sys->cpu->get_pc() & 0xf000, 0xe000);
}

static void write_cycles_ignore_ba() {
    // The 6510 honors RDY only on reads: with BA low, a read cycle stalls and
    // a write cycle goes through.
    auto sys = std::make_unique<C64System>();
    auto& bus = sys->bus;
    bus.vic.write(VIC_II::CR1, 0x1b);               // display on: bad lines occur
    int stalled_reads = 0, completed_writes = 0;
    for (int cycle = 0; cycle < 3 * 312 * 65; ++cycle) {
        sys->cpu->cycle_is_write = (cycle & 1) != 0;
        const bool available = bus.world_tick();
        if (!bus.vic.is_ba_low()) continue;
        if (sys->cpu->cycle_is_write) { CHECK(available); ++completed_writes; }
        else { CHECK(!available); ++stalled_reads; }
    }
    sys->cpu->cycle_is_write = false;
    CHECK(stalled_reads > 0);
    CHECK(completed_writes > 0);
}

static void hle_rejects_non_d64() {
    // The HLE drive writes sector data back to its image: anything that is
    // not a D64 layout (a G64 in particular) must be refused.
    const char* path = "tests/_hle_reject.g64";
    {
        std::vector<uint8_t> g64(174848, 0);
        std::memcpy(g64.data(), "GCR-1541", 8);
        std::ofstream f(path, std::ios::binary);
        f.write((const char*)g64.data(), g64.size());
    }
    C1541HLE drive;
    CHECK(!drive.mount_d64(path));
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        std::vector<uint8_t> big(330000, 0);
        f.write((const char*)big.data(), big.size());
    }
    CHECK(!drive.mount_d64(path));
    std::remove(path);
}

static void iec_outputs_follow_the_pin_level() {
    // CIA2 PA3-5 feed inverters: a high pin pulls its IEC line low. A pin set
    // as an input floats high (pull-up), so it pulls the line too. Some demo
    // loaders send their bits by switching $DD02 and leaving $DD00 alone.
    auto bus = std::make_unique<C64Bus>();
    bus->drive_mode = C64Bus::DRIVE_LLE;
    bus->write(0xdd00, 0x03); bus->write(0xdd02, 0x3f);  // all driven low: released
    CHECK(!bus->iec.atn_c64); CHECK(!bus->iec.clk_c64); CHECK(!bus->iec.data_c64);
    bus->write(0xdd02, 0x37);                            // PA3 input: ATN pulled
    CHECK(bus->iec.atn_c64); CHECK(!bus->iec.clk_c64); CHECK(!bus->iec.data_c64);
    bus->write(0xdd02, 0x2f);                            // PA4 input: CLK pulled
    CHECK(!bus->iec.atn_c64); CHECK(bus->iec.clk_c64); CHECK(!bus->iec.data_c64);
    bus->write(0xdd02, 0x1f);                            // PA5 input: DATA pulled
    CHECK(!bus->iec.atn_c64); CHECK(!bus->iec.clk_c64); CHECK(bus->iec.data_c64);
    bus->write(0xdd02, 0x3f); bus->write(0xdd00, 0x3b);  // driven outputs as before
    CHECK(bus->iec.atn_c64); CHECK(bus->iec.clk_c64); CHECK(bus->iec.data_c64);
}

static void render_frames(VIC_II& vic) {
    for (int i = 0; i < 2; ++i) while (!vic.execute_cycle()) {}
}

static void ultimax_graphics() {
    // Render a known glyph from cartridge ROMH, then switch banks and modes.
    // The VIC sees the upper 4K of ROMH at $3000 in each of its four banks.
    for (bool pal : {false, true}) for (int bank = 0; bank < 4; ++bank) {
        auto bus = std::make_unique<C64Bus>();
        auto& v = bus->vic;
        std::memset(bus->ram, 0, sizeof(bus->ram));
        std::memset(bus->char_rom, 0, sizeof(bus->char_rom));
        std::memset(bus->cart_rom_h, 0, sizeof(bus->cart_rom_h));
        std::memset(bus->color_ram, 7, sizeof(bus->color_ram));
        bus->ram[bank * 0x4000 + 0x400] = 1;
        std::memset(bus->cart_rom_h + 0x1008, 0xff, 8);
        // Sprite data also comes from ROMH, through both fetch phases.
        bus->ram[bank * 0x4000 + 0x7f8] = 0xc0;
        std::memset(bus->cart_rom_h + 0x1000, 0xff, 63);
        bus->exrom = 1; bus->game = 0;
        bus->cart_state.current_bank = 0;
        v.reset(); v.set_pal(pal); v.set_vic_bank(bank * 0x4000);
        v.set_output_offsets(96, 20);
        v.write(VIC_II::CR1, 0x1b); v.write(VIC_II::CR2, 8);
        v.write(VIC_II::MEMPTR, 0x1c); // screen $0400, glyphs $3000
        v.write(VIC_II::B0C, 6);
        v.write(VIC_II::SP0X, 64); v.write(VIC_II::SP0Y, 70);
        v.write(VIC_II::SP0C, 3); v.write(VIC_II::SPENA, 1);
        auto pixel = [&] { return v.frame_buffer[(51 - 20) * C64_SCREEN_WIDTH + 32]; };
        auto sprite = [&] { return v.frame_buffer[(71 - 20) * C64_SCREEN_WIDTH + 72]; };
        render_frames(v);
        CHECK_EQ(pixel(), C64_PALETTE[7]);
        CHECK_EQ(sprite(), C64_PALETTE[3]);
        bus->cart_state.current_bank = 1; // blank ROMH bank
        render_frames(v);
        CHECK_EQ(pixel(), C64_PALETTE[6]);
        CHECK_EQ(sprite(), C64_PALETTE[6]);
        bus->cart_state.current_bank = 0;
        bus->game = 1; // no cartridge: underlying RAM is blank
        render_frames(v);
        CHECK_EQ(pixel(), C64_PALETTE[6]);
        // Ultimax also disables the built-in character ROM overlay.
        bus->game = 0;
        std::memset(bus->ram + bank * 0x4000 + 0x1008, 0xff, 8);
        v.write(VIC_II::MEMPTR, 0x14);
        render_frames(v);
        CHECK_EQ(pixel(), C64_PALETTE[7]);
        bus->game = 1;
        render_frames(v);
        CHECK_EQ(pixel(), C64_PALETTE[(bank & 1) ? 7 : 6]);
    }
}
static void run_all() { keyboard_scanning(); restore_shares_the_nmi_line(); write_cycles_ignore_ba(); hle_rejects_non_d64(); iec_outputs_follow_the_pin_level(); ultimax_graphics(); }
TEST_MAIN()
