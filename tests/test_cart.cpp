// Cartridge banking unit test: verifies ROML/ROMH respect the 6510 port
// (LORAM/HIRAM) so a cart banked out exposes the RAM underneath.
#include "microtest.h"
#include "commodore64.h"

static void run_all() {
    static C64Bus bus;            // ~1MB (cart ROM banks) -> not on the stack
    bus.cpu_ddr = 0x2F;           // bits 0-2 are outputs (LORAM/HIRAM/CHAREN)

    // ---- 8K cartridge (EXROM=0, GAME=1) ----
    bus.exrom = 0; bus.game = 1;
    bus.cart_state.type = CART_NORMAL;
    bus.cart_state.current_bank = 0;
    bus.cart_rom_l[0] = 0xC0;     // ROML first byte
    bus.ram[0x8000]   = 0x5A;     // RAM under ROML

    bus.cpu_port_val = 0x37;      // LORAM=1 HIRAM=1 -> ROML visible
    CHECK_EQ(bus.read(0x8000), 0xC0);
    bus.cpu_port_val = 0x36;      // LORAM=0 -> banked out -> RAM
    CHECK_EQ(bus.read(0x8000), 0x5A);

    // ---- 16K cartridge (EXROM=0, GAME=0) ----
    bus.exrom = 0; bus.game = 0;
    bus.cart_rom_l[0] = 0xAA; bus.cart_rom_h[0] = 0xBB;
    bus.ram[0x8000] = 0x11; bus.ram[0xA000] = 0x22;

    bus.cpu_port_val = 0x37;      // LORAM=1 HIRAM=1
    CHECK_EQ(bus.read(0x8000), 0xAA);   // ROML
    CHECK_EQ(bus.read(0xA000), 0xBB);   // ROMH
    bus.cpu_port_val = 0x36;      // LORAM=0 HIRAM=1
    CHECK_EQ(bus.read(0x8000), 0x11);   // ROML banked out -> RAM
    CHECK_EQ(bus.read(0xA000), 0xBB);   // ROMH still visible (HIRAM=1)
    bus.cpu_port_val = 0x34;      // LORAM=0 HIRAM=0
    CHECK_EQ(bus.read(0xA000), 0x22);   // ROMH banked out -> RAM

    // ---- Ultimax (EXROM=1, GAME=0): writes only land in $0000-$0FFF RAM ----
    bus.exrom = 1; bus.game = 0;
    bus.cpu_port_val = 0x37;
    bus.ram[0x2000] = 0x00;
    bus.write(0x2000, 0x99);            // unmapped hole -> ignored
    CHECK_EQ(bus.ram[0x2000], 0x00);
    bus.write(0x0500, 0x77);            // low RAM -> written
    CHECK_EQ(bus.ram[0x0500], 0x77);
}
TEST_MAIN()
