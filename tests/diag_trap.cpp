// Trace the instruction fetches of a Lorenz test around the 64K boundary and
// the 6510 port (TRAP16/TRAP17): load it via the HLE drive, RUN, and log every
// opcode/operand fetch whose PC is in $FFF0-$FFFF or $0000-$001F.
// Usage: diag_trap.exe [base] [prgdir] [test] [frames]
#include "commodore64.h"
#include <cstdio>
#include <string>

static C64System sys;
static int g_logged = 0;
static void type_str(const char* s) {
    while (*s) {
        int n = 0;
        for (; n < 10 && s[n]; ++n) sys.bus.ram[0x0277 + n] = (uint8_t)s[n];
        sys.bus.ram[0x00C6] = (uint8_t)n;
        s += n;
        for (int f = 0; f < 6; ++f) sys.run_frame();
    }
}
static void on_fetch(uint8_t value, void*) {
    uint16_t pc = sys.cpu->get_pc();       // already advanced past the fetched byte
    uint16_t at = (uint16_t)(pc - 1);
    if ((at >= 0xFFF0 || at < 0x20) && g_logged < 400) {
        g_logged++;
        std::printf("fetch %04X = %02X   A=%02X X=%02X Y=%02X S=%02X P=%02X  $00=%02X $01=%02X\n",
            at, value, sys.cpu->A, sys.cpu->X, sys.cpu->Y, sys.cpu->S, sys.cpu->P,
            sys.bus.cpu_ddr, sys.bus.cpu_port_val);
    }
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base   = (argc > 1) ? argv[1] : "x64/Release";
    std::string prgdir = (argc > 2) ? argv[2] : "x64/Release/games/tsuit215_d64/prg";
    std::string test   = (argc > 3) ? argv[3] : "TRAP16";
    int frames = (argc > 4) ? std::atoi(argv[4]) : 600;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(true);
    sys.bus.drive_mode = C64Bus::DRIVE_HLE;
    sys.bus.disk.set_virtual_directory(prgdir);
    for (int i = 0; i < 240; ++i) sys.run_frame();
    type_str(("LOAD\"" + test + "\",8\r").c_str());
    for (int i = 0; i < 30; ++i) sys.run_frame();
    sys.cpu->set_bus_callback(on_fetch, nullptr);
    type_str("RUN\r");
    for (int i = 0; i < frames && g_logged < 400; ++i) sys.run_frame();
    std::printf("end PC=$%04X\n", sys.cpu->get_pc());
    return 0;
}
