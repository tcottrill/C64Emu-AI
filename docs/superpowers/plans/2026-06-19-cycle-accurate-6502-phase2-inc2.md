# Cycle-Accurate 6502 — Phase 2 (Increment 2: branches + indexed + RMW) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans. Steps use checkbox (`- [ ]`).

**Goal:** Place the cycles of branches, indexed addressing (`abs,X`/`abs,Y`/`zp,X`/`zp,Y`), and read-modify-write instructions on their true cycles — including the page-cross dummy read and the RMW dummy-write-back.

**Architecture:** Reuse the Phase 1/2 primitives (`read_cycle`/`write_cycle`/`idle_cycle`). Branches emit taken/page-cross cycles via `idle_cycle`. Indexed modes emit operand fetches via `read_cycle` and a dummy read (always for store/RMW where `ticks!=4`, only on page cross for reads where `ticks==4`). RMW emits read + dummy-write-of-old-value + write-new via `read_cycle`/`write_cycle`. The leftover-lump keeps totals exact throughout.

**Tech Stack:** C++17, MSVC `cl.exe`, existing `tests/` harness.

**Build/run the unit test (from `C:\Source2026\C64Emu`):**
```
cl /nologo /std:c++17 /EHsc /I. tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp /Fe:tests\test_cycle_accuracy.exe /Fo:tests\ && tests\test_cycle_accuracy.exe
```

**Out of scope (next increment):** `(zp),Y`/`(zp,X)` indirect pointer cycles, per-cycle IRQ/NMI sampling, CMOS/NES/undocumented-only opcodes.

---

## Task 1: Record access values in the trace harness

**Files:** Modify `tests/test_cycle_accuracy.cpp`

- [ ] **Step 1: Add a `val` field so RMW dummy-vs-real writes can be told apart**

Replace the `struct Access { int cycle; uint16_t addr; char rw; };` line with:
```cpp
struct Access { int cycle; uint16_t addr; char rw; uint8_t val; };
```
Replace `trace_read`'s record line with:
```cpp
    if (g_trace_n < 64) g_trace[g_trace_n++] = { g_cycle, (uint16_t)a, 'R', g_mem[a & 0xFFFF] };
```
Replace `trace_write`'s record line with:
```cpp
    if (g_trace_n < 64) g_trace[g_trace_n++] = { g_cycle, (uint16_t)a, 'W', v };
```

- [ ] **Step 2: Build and run — existing tests still pass**

Expected: `test_cycle_accuracy: ALL PASS`

---

## Task 2: RMW (read + dummy-write-old + write-new)

**Files:** Modify `cpu_6502.cpp` (`inc6502`,`dec6502`,`asl6502`,`lsr6502`,`rol6502`,`ror6502`), `tests/test_cycle_accuracy.cpp`

- [ ] **Step 1: Add the failing RMW trace test**

Add and call from `main()`:
```cpp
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
            else        { w2c = g_trace[i].cycle; w2v = g_trace[i].val; }
        }
    CHECK(cycle_of(0xD020, 'R') == 4, "INC $abs read on cycle 4");
    CHECK(w1c == 5 && w1v == 0x40, "INC $abs dummy-write of OLD value on cycle 5");
    CHECK(w2c == 6 && w2v == 0x41, "INC $abs write of NEW value on cycle 6");
}
```

- [ ] **Step 2: Build/run — FAIL** (`INC $abs dummy-write of OLD value on cycle 5`: today there is only one write).

- [ ] **Step 3: Convert the six RMW bodies**

```cpp
void cpu_6502::inc6502()
{
	uint8_t m = read_cycle(savepc);
	write_cycle(savepc, m);              // RMW dummy write of the unmodified value
	uint8_t result = m + 1;
	write_cycle(savepc, result);
	set_nz(result);
}

void cpu_6502::dec6502()
{
	uint8_t m = read_cycle(savepc);
	write_cycle(savepc, m);
	uint8_t result = m - 1;
	write_cycle(savepc, result);
	set_nz(result);
}

void cpu_6502::asl6502()
{
	value = read_cycle(savepc);
	write_cycle(savepc, value);
	P = (P & ~F_C) | ((value >> 7) & F_C);
	value <<= 1;
	write_cycle(savepc, value);
	set_nz(value);
}

void cpu_6502::lsr6502()
{
	value = read_cycle(savepc);
	write_cycle(savepc, value);
	P = (P & ~F_C) | (value & F_C);
	value >>= 1;
	write_cycle(savepc, value);
	set_nz(value);
}

void cpu_6502::rol6502()
{
	saveflags = P & F_C;
	value = read_cycle(savepc);
	write_cycle(savepc, value);
	P = (P & ~F_C) | ((value >> 7) & F_C);
	value = (value << 1) | saveflags;
	write_cycle(savepc, value);
	set_nz(value);
}

void cpu_6502::ror6502()
{
	saveflags = P & F_C;
	value = read_cycle(savepc);
	write_cycle(savepc, value);
	P = (P & ~F_C) | (value & F_C);
	value >>= 1;
	if (saveflags) value |= F_N;
	write_cycle(savepc, value);
	set_nz(value);
}
```

- [ ] **Step 4: Build/run — `ALL PASS`.**

---

## Task 3: Indexed `abs,X` / `abs,Y` / `zp,X` / `zp,Y`

**Files:** Modify `cpu_6502.cpp` (`absx6502`,`absy6502`,`zpx6502`,`zpy6502`), `tests/test_cycle_accuracy.cpp`

- [ ] **Step 1: Add failing indexed trace tests**

Add and call from `main()`:
```cpp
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
```

- [ ] **Step 2: Build/run — these FAIL** (today operand fetches don't tick and there is no dummy read).

- [ ] **Step 3: Convert the four indexed addressing modes**

```cpp
void cpu_6502::absx6502()
{
	uint8_t lo = read_cycle(PC);
	uint8_t hi = read_cycle(PC + 1);
	uint16_t base = lo | (hi << 8);
	uint16_t addr = base + X;
	bool crossed = ((base ^ addr) & 0xFF00) != 0;
	if (ticks[opcode] == 4) {
		if (crossed) { read_cycle((base & 0xFF00) | (addr & 0x00FF)); clockticks6502++; }
	} else {
		read_cycle((base & 0xFF00) | (addr & 0x00FF));   // store/RMW: always a dummy read
	}
	savepc = addr;
	PC += 2;
}

void cpu_6502::absy6502()
{
	uint8_t lo = read_cycle(PC);
	uint8_t hi = read_cycle(PC + 1);
	uint16_t base = lo | (hi << 8);
	uint16_t addr = base + Y;
	bool crossed = ((base ^ addr) & 0xFF00) != 0;
	if (ticks[opcode] == 4) {
		if (crossed) { read_cycle((base & 0xFF00) | (addr & 0x00FF)); clockticks6502++; }
	} else {
		read_cycle((base & 0xFF00) | (addr & 0x00FF));
	}
	savepc = addr;
	PC += 2;
}

void cpu_6502::zpx6502()
{
	uint8_t zp = read_cycle(PC++);
	read_cycle(zp);                  // dummy read at the un-indexed zp (index-add cycle)
	savepc = (zp + X) & 0xFF;
}

void cpu_6502::zpy6502()
{
	uint8_t zp = read_cycle(PC++);
	read_cycle(zp);
	savepc = (zp + Y) & 0xFF;
}
```

- [ ] **Step 4: Build/run — `ALL PASS`.**

---

## Task 4: Branches

**Files:** Modify `cpu_6502.cpp` (`relative6502`, and the 8 branch instructions), `tests/test_cycle_accuracy.cpp`

- [ ] **Step 1: Add failing branch trace tests**

Add and call from `main()`:
```cpp
// BNE taken, no page cross (3 cyc): a read access on each of cycles 1,2,3.
static void test_trace_branch_taken() {
    g_trace_n = 0; g_cycle = 0;
    g_mem[0x0320] = 0xD0; g_mem[0x0321] = 0x10;   // BNE +$10 (Z clear -> taken)
    cpu_6502 cpu = make_trace_cpu();
    cpu.set_pc(0x0320);
    cpu.set_cycle_callback(clk_hook, nullptr);
    int n = cpu.step6502();
    CHECK(n == 3, "BNE taken (no cross) is 3 cycles");
    CHECK(g_cycle == 3, "BNE taken advances world exactly 3 cycles");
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
```
(These two already pass on totals via the lump, but adding them locks the behavior; the placement change in Step 3 keeps them green.)

- [ ] **Step 2: Build/run — confirm current state** (both pass on totals; this task hardens placement).

- [ ] **Step 3: Convert `relative6502` and the 8 branches**

Replace `relative6502`'s `savepc = get6502memory(PC++);` with `savepc = read_cycle(PC++);`.

For each of `bcc6502`, `bcs6502`, `beq6502`, `bne6502`, `bpl6502`, `bmi6502`, `bvc6502`, `bvs6502`, replace the taken body. They share this shape (only the flag test differs):
```cpp
	if (<cond>)
	{
		oldpc = PC;
		PC += (int8_t)(savepc);
		clockticks6502 += ((oldpc ^ PC) & 0xFF00) ? 2 : 1;
	}
```
with:
```cpp
	if (<cond>)
	{
		idle_cycle();                                   // taken: dummy opcode fetch
		oldpc = PC;
		PC += (int8_t)(savepc);
		if ((oldpc ^ PC) & 0xFF00) idle_cycle();        // page-cross: extra cycle
		clockticks6502 += ((oldpc ^ PC) & 0xFF00) ? 2 : 1;
	}
```
The flag conditions are: `bcc !(P&F_C)`, `bcs (P&F_C)`, `beq (P&F_Z)`, `bne !(P&F_Z)`, `bpl !(P&F_N)`, `bmi (P&F_N)`, `bvc !(P&F_V)`, `bvs (P&F_V)`. (`bcc6502` uses `// C-style cast` comment on its `PC +=` line — preserve surrounding text when matching.)

- [ ] **Step 4: Build/run — `ALL PASS`.**

---

## Task 5: Full-system regression

- [ ] **Step 1: Run the suite**

```
tests\run_tests.bat
```
Expected: `ALL TESTS PASSED`. Watch especially `diag_system`/`diag_dir` — the RMW dummy-write and indexed dummy reads are new bus activity; the KERNAL/DOS must still complete its transfers.

---

## Done criteria

- New trace tests pass: INC read@4/dummy-write-old@5/write-new@6; LDA abs,X read@4 (no cross) / dummy@4+read@5 (cross); STA abs,X dummy@4/write@5; LDA zp,X read@4; branch totals 3 (taken) / 2 (not taken).
- `run_tests.bat` → `ALL TESTS PASSED`.
- Branches, indexed modes, and RMW now place every bus cycle correctly; indirect modes + IRQ sampling remain for the next increment.
