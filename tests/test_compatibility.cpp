#include "microtest.h"
#include "commodore64.h"
#include <cstring>
#include <memory>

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
static void run_all() { keyboard_scanning(); ultimax_graphics(); }
TEST_MAIN()
