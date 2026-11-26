// tests/test_klaus.cpp
// Klaus Dormann 6502 functional test against the shared cpu_6502 core.
// The success trap of 6502_functional_test.bin (default build) is $3469.
// SKIPs when KLAUS_BIN is unset; run_tests.bat auto-detects the binary from the
// sibling 6502_Klaus_tests_c6502 checkout.
#include "cpu_6502.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

static uint8_t memory[65536];

static uint8_t mem_read(uint32_t addr, MemoryReadByte*) { return memory[addr & 0xFFFF]; }
static void mem_write(uint32_t addr, uint8_t data, MemoryWriteByte*) { memory[addr & 0xFFFF] = data; }

static MemoryReadByte read_handlers[] = {
    { 0x0000, 0xFFFF, mem_read, nullptr },
    { (uint32_t)-1, (uint32_t)-1, nullptr, nullptr }
};
static MemoryWriteByte write_handlers[] = {
    { 0x0000, 0xFFFF, mem_write, nullptr },
    { (uint32_t)-1, (uint32_t)-1, nullptr, nullptr }
};

int main(int argc, char* argv[]) {
    const char* bin = argc > 1 ? argv[1] : std::getenv("KLAUS_BIN");
    if (!bin || !*bin) { std::printf("SKIP: set KLAUS_BIN\n0 checks, 0 failures\n"); return 77; }   // 77 = skipped
    const uint16_t success = 0x3469;

    FILE* fp = std::fopen(bin, "rb");
    if (!fp) { std::printf("FAIL: cannot open %s\n", bin); return 1; }
    std::memset(memory, 0xFF, sizeof(memory));
    std::fread(memory, 1, 65536, fp);
    std::fclose(fp);
    memory[0xFFFC] = 0x00; memory[0xFFFD] = 0x04;   // test entry point $0400

    cpu_6502 cpu(memory, read_handlers, write_handlers, 0xFFFF, 0, CPU_NMOS_6502);
    cpu.reset6502();

    uint64_t total = 0;
    int stuck = 0;
    uint16_t last = 0xFFFF;
    while (total < 400000000ULL) {
        int c = cpu.step6502();
        total += c ? c : 1;
        uint16_t pc = cpu.get_pc();
        if (pc == success) {
            std::printf("Klaus NMOS: SUCCESS at $%04X after %llu cycles\n1 checks, 0 failures\n",
                        pc, (unsigned long long)total);
            return 0;
        }
        if (pc == last) {
            if (++stuck > 20) {
                std::printf("FAIL: stuck at $%04X (test id $%02X)\n1 checks, 1 failures\n", pc, memory[0x0200]);
                return 1;
            }
        } else stuck = 0;
        last = pc;
    }
    std::printf("FAIL: timeout\n1 checks, 1 failures\n");
    return 1;
}
