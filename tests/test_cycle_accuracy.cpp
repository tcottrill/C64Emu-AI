// tests/test_cycle_accuracy.cpp
// Unit tests for the opt-in cycle-accurate hook in cpu_6502.
// Build: see tests\run_tests.bat (compiles with cpu_6502.cpp + sys_log.cpp).
#include "cpu_6502.h"
#include <cstdio>
#include <cstdint>

static uint8_t g_mem[65536];
static int     g_ticks = 0;
static bool    count_hook(void*) { g_ticks++; return true; }   // bus always available

// Fall-through handler tables: a single terminator entry (lowAddr == (UINT32)-1)
// makes every access fall through to MEM[] inside get6502memory/put6502memory.
static MemoryReadByte  read_tab[]  = { { 0xFFFFFFFFu, 0xFFFFFFFFu, nullptr, nullptr } };
static MemoryWriteByte write_tab[] = { { 0xFFFFFFFFu, 0xFFFFFFFFu, nullptr, nullptr } };

// --- Phase 2 bus-trace harness: record the world-cycle of each memory access ---
struct Access { int cycle; uint16_t addr; char rw; uint8_t val; };
static Access g_trace[64];
static int    g_trace_n = 0;
static int    g_cycle = 0;
static bool   clk_hook(void*) { g_cycle++; return true; }   // advance world, never stall

static uint8_t trace_read(unsigned int a, MemoryReadByte*) {
    if (g_trace_n < 64) g_trace[g_trace_n++] = { g_cycle, (uint16_t)a, 'R', g_mem[a & 0xFFFF] };
    return g_mem[a & 0xFFFF];
}
static void trace_write(unsigned int a, unsigned char v, MemoryWriteByte*) {
    if (g_trace_n < 64) g_trace[g_trace_n++] = { g_cycle, (uint16_t)a, 'W', v };
    g_mem[a & 0xFFFF] = v;
}
static MemoryReadByte  trace_rtab[] = { { 0x0000u, 0xFFFFu, trace_read,  nullptr },
                                        { 0xFFFFFFFFu, 0xFFFFFFFFu, nullptr, nullptr } };
static MemoryWriteByte trace_wtab[] = { { 0x0000u, 0xFFFFu, trace_write, nullptr },
                                        { 0xFFFFFFFFu, 0xFFFFFFFFu, nullptr, nullptr } };

static cpu_6502 make_trace_cpu() {
    return cpu_6502(g_mem, trace_rtab, trace_wtab, 0xFFFF, 0, CPU_NMOS_6502);
}
static int cycle_of(uint16_t addr, char rw) {
    for (int i = 0; i < g_trace_n; ++i)
        if (g_trace[i].addr == addr && g_trace[i].rw == rw) return g_trace[i].cycle;
    return -1;
}

static int g_fail = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FAIL: %s\n", msg); g_fail = 1; } } while (0)

static cpu_6502 make_cpu() {
    return cpu_6502(g_mem, read_tab, write_tab, 0xFFFF, 0, CPU_NMOS_6502);
}

// Hook OFF -> legacy mode: the hook is never called.
static void test_hook_off_silent() {
    cpu_6502 cpu = make_cpu();
    g_mem[0x0200] = 0xEA;             // NOP (2 cycles)
    cpu.set_pc(0x0200);
    g_ticks = 0;
    int n = cpu.step6502();
    CHECK(n == 2, "NOP should report 2 cycles");
    CHECK(g_ticks == 0, "hook must NOT fire when unset");
}

// Hook ON -> world advances exactly ticks[opcode] times.
static void test_hook_counts_cycles() {
    struct { uint16_t at; uint8_t b0, b1, b2; int len; int cyc; const char* name; } cases[] = {
        { 0x0300, 0xEA, 0x00, 0x00, 1, 2, "NOP impl" },
        { 0x0310, 0xA9, 0x42, 0x00, 2, 2, "LDA #imm" },
        { 0x0320, 0xA5, 0x80, 0x00, 2, 3, "LDA zp" },
        { 0x0330, 0xAD, 0x00, 0x05, 3, 4, "LDA abs" },
        { 0x0340, 0x0E, 0x00, 0x05, 3, 6, "ASL abs (RMW)" },
    };
    for (auto& c : cases) {
        cpu_6502 cpu = make_cpu();
        g_mem[c.at] = c.b0; g_mem[c.at + 1] = c.b1; g_mem[c.at + 2] = c.b2;
        cpu.set_pc(c.at);
        cpu.set_cycle_callback(count_hook, nullptr);
        g_ticks = 0;
        int n = cpu.step6502();
        CHECK(n == c.cyc, c.name);
        CHECK(g_ticks == c.cyc, c.name);   // world advanced exactly N cycles
    }
}

// Running with the hook ON must leave identical CPU/memory state as hook OFF.
static void test_behavior_parity() {
    struct { uint16_t at; uint8_t b[3]; int len; } progs[] = {
        { 0x0400, { 0xA9, 0x42, 0x00 }, 2 },   // LDA #$42
        { 0x0410, { 0x8D, 0x00, 0x05 }, 3 },   // STA $0500
        { 0x0420, { 0xEE, 0x00, 0x05 }, 3 },   // INC $0500 (RMW)
        { 0x0430, { 0xE8, 0x00, 0x00 }, 1 },   // INX
    };
    for (auto& p : progs) {
        uint8_t a_off, x_off, y_off, pf_off, s_off, m_off;
        uint8_t a_on,  x_on,  y_on,  pf_on,  s_on,  m_on;

        // hook OFF
        { cpu_6502 cpu = make_cpu();
          for (int i = 0; i < p.len; ++i) g_mem[p.at + i] = p.b[i];
          g_mem[0x0500] = 0x10; cpu.set_pc(p.at);
          cpu.m6502_set_reg(cpu_6502::M6502_X, 0x05);
          cpu.step6502();
          a_off = cpu.m6502_get_reg(cpu_6502::M6502_A); x_off = cpu.m6502_get_reg(cpu_6502::M6502_X);
          y_off = cpu.m6502_get_reg(cpu_6502::M6502_Y); pf_off = cpu.m6502_get_reg(cpu_6502::M6502_P);
          s_off = cpu.m6502_get_reg(cpu_6502::M6502_S); m_off = g_mem[0x0500]; }

        // hook ON
        { cpu_6502 cpu = make_cpu();
          for (int i = 0; i < p.len; ++i) g_mem[p.at + i] = p.b[i];
          g_mem[0x0500] = 0x10; cpu.set_pc(p.at);
          cpu.m6502_set_reg(cpu_6502::M6502_X, 0x05);
          cpu.set_cycle_callback(count_hook, nullptr); g_ticks = 0;
          cpu.step6502();
          a_on = cpu.m6502_get_reg(cpu_6502::M6502_A); x_on = cpu.m6502_get_reg(cpu_6502::M6502_X);
          y_on = cpu.m6502_get_reg(cpu_6502::M6502_Y); pf_on = cpu.m6502_get_reg(cpu_6502::M6502_P);
          s_on = cpu.m6502_get_reg(cpu_6502::M6502_S); m_on = g_mem[0x0500]; }

        CHECK(a_off == a_on && x_off == x_on && y_off == y_on &&
              pf_off == pf_on && s_off == s_on && m_off == m_on, "hook parity");
    }
}

// A hook that reports the bus UNAVAILABLE for the first `g_stall_remaining` calls,
// then available. A stalled read must re-tick the world until the bus frees.
static int g_stall_remaining = 0;
static int g_stall_calls = 0;
static bool stall_hook(void*) { g_stall_calls++; if (g_stall_remaining > 0) { g_stall_remaining--; return false; } return true; }

static void test_ba_stall_on_read() {
    cpu_6502 cpu = make_cpu();
    g_mem[0x0500] = 0xEA;                  // NOP (2 cycles): fetch is a read, stalls
    cpu.set_pc(0x0500);
    cpu.set_cycle_callback(stall_hook, nullptr);
    g_stall_remaining = 3;                 // bus low for 3 cycles before the fetch read
    g_stall_calls = 0;
    int n = cpu.step6502();
    CHECK(n == 2, "stall: reported cycles unchanged (2)");
    CHECK(g_stall_calls == 2 + 3, "stall: world advanced base + 3 stall cycles");
}

// LDA #imm: the (immediate) data read is the 2nd cycle.
static void test_trace_imm_read() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xA9; g_mem[0x0301] = 0x55;          // LDA #$55
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0x0301, 'R') == 2, "LDA #imm operand read on cycle 2");
}

// LDA $zp: opcode(1) addr(2) data(3).
static void test_trace_zp_read() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xA5; g_mem[0x0301] = 0x80;  // LDA $80
    g_mem[0x0080] = 0x42;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0x0080, 'R') == 3, "LDA $zp data read on cycle 3");
}
// LDA $abs: opcode(1) lo(2) hi(3) data(4).
static void test_trace_abs_read() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xAD; g_mem[0x0301] = 0x12; g_mem[0x0302] = 0xD0;  // LDA $D012
    g_mem[0xD012] = 0x99;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD012, 'R') == 4, "LDA $abs data read on cycle 4");
}

// STA $abs: opcode(1) lo(2) hi(3) write(4).
static void test_trace_sta_abs() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0x8D; g_mem[0x0301] = 0x20; g_mem[0x0302] = 0xD0;  // STA $D020
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300);
    cpu.m6502_set_reg(cpu_6502::M6502_A, 0x07);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD020, 'W') == 4, "STA $abs write on cycle 4");
}
// STA $zp: opcode(1) addr(2) write(3).
static void test_trace_sta_zp() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0x85; g_mem[0x0301] = 0x90;  // STA $90
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300);
    cpu.m6502_set_reg(cpu_6502::M6502_A, 0x07);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0x0090, 'W') == 3, "STA $zp write on cycle 3");
}

// INC $abs (6 cyc): op(1) lo(2) hi(3) read(4) dummy-write-old(5) write-new(6).
static void test_trace_inc_abs() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xEE; g_mem[0x0301] = 0x20; g_mem[0x0302] = 0xD0;  // INC $D020
    g_mem[0xD020] = 0x40;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    int w1c = -1, w2c = -1; uint8_t w1v = 0, w2v = 0;
    for (int i = 0; i < g_trace_n; ++i)
        if (g_trace[i].addr == 0xD020 && g_trace[i].rw == 'W') {
            if (w1c < 0) { w1c = g_trace[i].cycle; w1v = g_trace[i].val; }
            else         { w2c = g_trace[i].cycle; w2v = g_trace[i].val; }
        }
    CHECK(cycle_of(0xD020, 'R') == 4, "INC $abs read on cycle 4");
    CHECK(w1c == 5 && w1v == 0x40, "INC $abs dummy-write of OLD value on cycle 5");
    CHECK(w2c == 6 && w2v == 0x41, "INC $abs write of NEW value on cycle 6");
}

// LDA $abs,X no page cross (4 cyc): data read on cycle 4, no dummy.
static void test_trace_absx_nocross() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xBD; g_mem[0x0301] = 0x00; g_mem[0x0302] = 0xD0;  // LDA $D000,X
    g_mem[0xD005] = 0x77;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_X, 0x05);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD005, 'R') == 4, "LDA $abs,X (no cross) read on cycle 4");
}
// LDA $abs,X with page cross (5 cyc): dummy read on 4 (wrong page), data read on 5.
static void test_trace_absx_cross() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xBD; g_mem[0x0301] = 0xFF; g_mem[0x0302] = 0xD0;  // LDA $D0FF,X
    g_mem[0xD1FE] = 0x88;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_X, 0xFF);   // $D0FF+$FF=$D1FE
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD0FE, 'R') == 4, "LDA $abs,X (cross) dummy read wrong-page on cycle 4");
    CHECK(cycle_of(0xD1FE, 'R') == 5, "LDA $abs,X (cross) data read on cycle 5");
}
// STA $abs,X (5 cyc): always a dummy read on 4, write on 5.
static void test_trace_stax() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0x9D; g_mem[0x0301] = 0x00; g_mem[0x0302] = 0xD0;  // STA $D000,X
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_X, 0x05);
    cpu.m6502_set_reg(cpu_6502::M6502_A, 0x33);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD005, 'R') == 4, "STA $abs,X dummy read on cycle 4");
    CHECK(cycle_of(0xD005, 'W') == 5, "STA $abs,X write on cycle 5");
}
// LDA $zp,X (4 cyc): addr(2) dummy-read(3) data(4).
static void test_trace_zpx() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xB5; g_mem[0x0301] = 0x80;  // LDA $80,X
    g_mem[0x0085] = 0x11;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_X, 0x05);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0x0085, 'R') == 4, "LDA $zp,X data read on cycle 4");
}

// BNE taken, no page cross (3 cyc).
static void test_trace_branch_taken() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0320] = 0xD0; g_mem[0x0321] = 0x10;   // BNE +$10 (Z clear -> taken)
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0320);
    cpu.set_cycle_callback(clk_hook, nullptr);
    int n = cpu.step6502();
    CHECK(n == 3 && g_cycle == 3, "BNE taken (no cross) advances world exactly 3 cycles");
}
// BEQ not taken (2 cyc).
static void test_trace_branch_nottaken() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0320] = 0xF0; g_mem[0x0321] = 0x10;   // BEQ +$10 (Z clear -> not taken)
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0320);
    cpu.set_cycle_callback(clk_hook, nullptr);
    int n = cpu.step6502();
    CHECK(n == 2 && g_cycle == 2, "BEQ not taken is 2 cycles");
}

// LDA ($zp),Y no cross (5 cyc): op(1) ptr(2) lo(3) hi(4) data(5).
static void test_trace_indy_nocross() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xB1; g_mem[0x0301] = 0x80;  // LDA ($80),Y
    g_mem[0x0080] = 0x00; g_mem[0x0081] = 0xD0;  // ptr -> $D000
    g_mem[0xD005] = 0x5A;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_Y, 0x05);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD005, 'R') == 5, "LDA ($zp),Y (no cross) data read on cycle 5");
}
// LDA ($zp),Y page cross (6 cyc): dummy read wrong-page on 5, data on 6.
static void test_trace_indy_cross() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xB1; g_mem[0x0301] = 0x80;  // LDA ($80),Y
    g_mem[0x0080] = 0xFF; g_mem[0x0081] = 0xD0;  // ptr -> $D0FF
    g_mem[0xD101] = 0x6B;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_Y, 0x02);   // $D0FF+2=$D101
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD001, 'R') == 5, "LDA ($zp),Y (cross) dummy read wrong-page on cycle 5");
    CHECK(cycle_of(0xD101, 'R') == 6, "LDA ($zp),Y (cross) data read on cycle 6");
}
// LDA ($zp,X) (6 cyc): op(1) zp(2) dummy(3) lo(4) hi(5) data(6).
static void test_trace_indx() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0xA1; g_mem[0x0301] = 0x80;  // LDA ($80,X)
    g_mem[0x0082] = 0x00; g_mem[0x0083] = 0xD0;  // ($80+X=$82) -> $D000
    g_mem[0xD000] = 0x3C;
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_X, 0x02);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD000, 'R') == 6, "LDA ($zp,X) data read on cycle 6");
}
// STA ($zp),Y (6 cyc): always a dummy read on 5, write on 6.
static void test_trace_stay() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0300] = 0x91; g_mem[0x0301] = 0x80;  // STA ($80),Y
    g_mem[0x0080] = 0x00; g_mem[0x0081] = 0xD0;  // ptr -> $D000
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0300); cpu.m6502_set_reg(cpu_6502::M6502_Y, 0x05);
    cpu.m6502_set_reg(cpu_6502::M6502_A, 0x42);
    cpu.set_cycle_callback(clk_hook, nullptr);
    cpu.step6502();
    CHECK(cycle_of(0xD005, 'R') == 5, "STA ($zp),Y dummy read on cycle 5");
    CHECK(cycle_of(0xD005, 'W') == 6, "STA ($zp),Y write on cycle 6");
}

int main() {
    test_hook_off_silent();
    test_hook_counts_cycles();
    test_behavior_parity();
    test_ba_stall_on_read();
    test_trace_imm_read();
    test_trace_zp_read();
    test_trace_abs_read();
    test_trace_sta_abs();
    test_trace_sta_zp();
    test_trace_inc_abs();
    test_trace_absx_nocross();
    test_trace_absx_cross();
    test_trace_stax();
    test_trace_zpx();
    test_trace_branch_taken();
    test_trace_branch_nottaken();
    test_trace_indy_nocross();
    test_trace_indy_cross();
    test_trace_indx();
    test_trace_stay();
    if (g_fail) { std::printf("test_cycle_accuracy: FAILURES\n"); return 1; }
    std::printf("test_cycle_accuracy: ALL PASS\n");
    return 0;
}
