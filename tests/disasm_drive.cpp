// Disassemble key regions of the 1541 DOS ROM to understand ATN handling.
#include "cpu_6502.h"
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <cstdlib>

static uint8_t MEM[0x10000];

static void dis(cpu_6502& cpu, uint16_t start, uint16_t end, const char* tag) {
    std::printf("\n=== %s  $%04X-$%04X ===\n", tag, start, end);
    uint16_t pc = start;
    while (pc < end) {
        int n = 0;
        std::string s = cpu.disassemble(pc, &n);
        if (n < 1) n = 1;
        std::printf("$%04X: %s\n", pc, s.c_str());
        pc += n;
    }
}

int main(int argc, char** argv) {
    const char* rom = (argc > 1) ? argv[1] : "x64/Release/roms/dos1541";
    std::ifstream f(rom, std::ios::binary);
    if (!f) { std::printf("cannot open %s\n", rom); return 2; }
    f.read(reinterpret_cast<char*>(MEM + 0xC000), 0x4000);

    static MemoryReadByte  rh[1] = { { (unsigned)-1, (unsigned)-1, nullptr, nullptr } };
    static MemoryWriteByte wh[1] = { { (unsigned)-1, (unsigned)-1, nullptr, nullptr } };
    cpu_6502 cpu(MEM, rh, wh, 0xFFFF, 0, CPU_NMOS_6502);

    uint16_t irqv = MEM[0xFFFE] | (MEM[0xFFFF] << 8);
    std::printf("RESET=$%04X  IRQ=$%04X  NMI=$%04X\n",
        MEM[0xFFFC] | (MEM[0xFFFD] << 8), irqv, MEM[0xFFFA] | (MEM[0xFFFB] << 8));

    uint16_t rst = MEM[0xFFFC] | (MEM[0xFFFD] << 8);
    dis(cpu, rst, rst + 100, "RESET/init");
    return 0;
}
