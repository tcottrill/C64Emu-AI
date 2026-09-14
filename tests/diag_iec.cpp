// Headless IEC diagnostic / repro for the OPEN15,8,15 hang.
// Boots the drive to idle, asserts ATN (as the C64 does at the start of LISTEN),
// and observes whether the drive takes its VIA1 CA1 (ATN) interrupt and responds
// on the DATA line. Run: build via run_tests / cl, set DOS1541_ROM.
#include "microtest.h"
#include "c1541_lle.h"
#include "iec_bus.h"
#include <cstdlib>

static void run_all() {
    const char* rompath = std::getenv("DOS1541_ROM");
    if (!rompath) { std::printf("SKIP: set DOS1541_ROM\n"); return; }

    C1541 drive;
    IECBus bus;
    CHECK(drive.load_rom(rompath));
    drive.set_iec(&bus);
    drive.reset();

    // Boot to idle.
    for (int i = 0; i < 1600000; ++i) drive.tick();

    uint16_t idle_pc = drive.cpu_pc();
    uint16_t irq_vec = drive.cpu_read(0xFFFE) | (drive.cpu_read(0xFFFF) << 8);
    uint8_t  ifr_idle = drive.via1_ref().getIFR();
    uint8_t  ier_idle = drive.via1_ref().getIER();
    bool     irqline_idle = drive.via1_ref().irqLine();
    uint8_t  pb_idle = drive.via1_ref().getPortBOutput();

    std::printf("--- IDLE STATE ---\n");
    std::printf("idle_pc       = $%04X\n", idle_pc);
    std::printf("irq_vector    = $%04X\n", irq_vec);
    std::printf("via1 IFR      = $%02X\n", ifr_idle);
    std::printf("via1 IER      = $%02X\n", ier_idle);
    std::printf("via1 irqLine  = %d\n", irqline_idle ? 1 : 0);
    std::printf("via1 PB(out)  = $%02X  (PB4/ATNA=%d)\n", pb_idle, (pb_idle & 0x10) ? 1 : 0);
    std::printf("DATA low      = %d   CLK low = %d   ATN low = %d\n",
                bus.data_low(), bus.clk_low(), bus.atn_low());

    // --- C64 asserts ATN (start of LISTEN). Controller also pulls CLK low. ---
    bus.atn_c64 = true;
    bus.clk_c64 = true;

    bool   took_irq = false;
    bool   ca1_flag_set = false;
    bool   irqline_went_true = false;
    bool   data_pulled_by_drive = false;
    uint16_t pc_after_atn_min = 0xFFFF, pc_after_atn_max = 0x0000;

    for (int i = 0; i < 20000; ++i) {
        drive.tick();
        uint16_t pc = drive.cpu_pc();
        if (pc < pc_after_atn_min) pc_after_atn_min = pc;
        if (pc > pc_after_atn_max) pc_after_atn_max = pc;
        if (pc == irq_vec) took_irq = true;
        if (drive.via1_ref().getIFR() & 0x02) ca1_flag_set = true;   // CA1 flag
        if (drive.via1_ref().irqLine()) irqline_went_true = true;
        if (bus.data_drive) data_pulled_by_drive = true;
    }

    std::printf("\n--- AFTER ATN ASSERTED (20000 cycles) ---\n");
    std::printf("CA1 IFR flag set     = %d\n", ca1_flag_set);
    std::printf("via1 irqLine went hi = %d\n", irqline_went_true);
    std::printf("CPU vectored to IRQ  = %d   (irq_vec=$%04X)\n", took_irq, irq_vec);
    std::printf("PC range after ATN   = $%04X..$%04X\n", pc_after_atn_min, pc_after_atn_max);
    std::printf("drive pulled DATA    = %d\n", data_pulled_by_drive);
    std::printf("final DATA low=%d CLK low=%d ATN low=%d\n",
                bus.data_low(), bus.clk_low(), bus.atn_low());

    // The DIAGNOSTIC EXPECTATION (what a working drive must do):
    // when ATN is asserted, VIA1 must request IRQ AND the CPU must service it.
    CHECK(ca1_flag_set);          // VIA saw the ATN edge
    CHECK(irqline_went_true);     // VIA raised its IRQ line
    CHECK(took_irq);              // <-- CPU actually serviced it (the suspected gap)
}
TEST_MAIN()
