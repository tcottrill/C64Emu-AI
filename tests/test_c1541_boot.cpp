#include "microtest.h"
#include "c1541_lle.h"
#include <cstdlib>

static void run_all() {
    C1541 drive;
    const char* rom = std::getenv("DOS1541_ROM");   // path to dos1541 16KB image
    if (!rom) { std::printf("SKIP: set DOS1541_ROM to the dos1541 image path\n"); return; }
    CHECK(drive.load_rom(rom));
    CHECK(drive.rom_loaded());

    drive.reset();
    // Reset vector must land in ROM space.
    CHECK(drive.cpu_pc() >= 0xC000);

    // Run ~2 million cycles (~2 emulated seconds). The DOS RAM-tests, then idles.
    bool stayed_in_space = true;
    for (int i = 0; i < 2000000; ++i) {
        drive.tick();
        uint16_t pc = drive.cpu_pc();
        // PC should be in ROM ($C000+) or low RAM/IO during routines; flag a wedge
        // into the big unmapped hole $2000-$BFFF as a failure.
        if (pc >= 0x2000 && pc < 0xC000) { stayed_in_space = false; break; }
    }
    CHECK(stayed_in_space);

    // After boot the drive should be parked in the upper ROM idle loop.
    CHECK(drive.cpu_pc() >= 0xE000);
}
TEST_MAIN()
