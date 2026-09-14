# Cycle-Accurate 6502 — Phase 2 (Increment 1: read/write placement) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make the data read of load/compare/logic instructions and the data write of stores land on their true cycle for immediate / zero-page / absolute addressing — the bulk of the instructions in a 1541 serial loop.

**Architecture:** Generalize the Phase 1 `fetch_cycle` into a `read_cycle` (tick world + BA-stall + `get6502memory`) and add `write_cycle` (tick world + `put6502memory`, no stall). Route the operand fetches of `immediate`/`zp`/`abs` and the data accesses of the load/compare/logic/store instructions through them. The leftover-lump keeps every instruction's *total* at `ticks[opcode]` so un-converted modes never regress. A new per-cycle bus-trace test asserts each access lands on the right cycle.

**Tech Stack:** C++17, MSVC `cl.exe`, existing `tests/` harness. Build env: `tests/run_tests.bat` (vcvars64 path inside).

**Reference:** Spec [docs/superpowers/specs/2026-06-19-cycle-accurate-6502-design.md](../specs/2026-06-19-cycle-accurate-6502-design.md) §"Conversion catalogue". Builds on Phase 1 plan (hook + `fetch_cycle`/`idle_cycle` + leftover-lump already landed).

**Build/run one test (from `C:\Source2026\C64Emu` in an MSVC shell):**
```
cl /nologo /std:c++17 /EHsc /I. tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp /Fe:tests\test_cycle_accuracy.exe /Fo:tests\ && tests\test_cycle_accuracy.exe
```

**Out of scope (later Phase 2 increments):** indexed modes + page-cross dummy reads (`absx`/`absy`/`zpx`/`zpy`), RMW dummy-write-back (`inc`/`dec`/`asl`/`lsr`/`rol`/`ror`), `(zp,X)`/`(zp),Y` pointer cycles, branches/stack/`JSR`/`RTS`/`RTI`/`BRK`, per-cycle IRQ/NMI sampling, CMOS/NES/undocumented variants.

---

## Task 1: Generalize `fetch_cycle` → `read_cycle`, add `write_cycle`

**Files:**
- Modify: `cpu_6502.h` (private primitive declarations)
- Modify: `cpu_6502.cpp` (primitive definitions + the fetch call site in `step6502`)

- [ ] **Step 1: Rename the declaration and add `write_cycle` in `cpu_6502.h`**

Replace:
```cpp
	inline uint8_t fetch_cycle(uint16_t addr);  // tick world (BA-stall on read) then fetch
	inline void    idle_cycle();                // tick world for an internal/dummy cycle
```
with:
```cpp
	inline uint8_t read_cycle(uint16_t addr);          // tick world (BA-stall) then read
	inline void    write_cycle(uint16_t addr, uint8_t v); // tick world then write (no stall)
	inline void    idle_cycle();                       // tick world for an internal/dummy cycle
```

- [ ] **Step 2: Rename the definition and add `write_cycle` in `cpu_6502.cpp`**

Replace the `fetch_cycle` definition (just above `step6502`):
```cpp
inline uint8_t cpu_6502::fetch_cycle(uint16_t addr)
{
	if (cycle_cb) {
		// Advance the world; a read stalls while the bus is unavailable (BA low).
		while (!cycle_cb(cycle_user)) { /* CPU frozen: world advances, read waits */ }
		cycles_emitted++;
	}
	return get6502memory(addr);
}
```
with:
```cpp
inline uint8_t cpu_6502::read_cycle(uint16_t addr)
{
	if (cycle_cb) {
		// Advance the world; a read stalls while the bus is unavailable (BA low).
		while (!cycle_cb(cycle_user)) { /* CPU frozen: world advances, read waits */ }
		cycles_emitted++;
	}
	return get6502memory(addr);
}

inline void cpu_6502::write_cycle(uint16_t addr, uint8_t v)
{
	if (cycle_cb) { cycle_cb(cycle_user); cycles_emitted++; }   // writes never stall
	put6502memory(addr, v);
}
```

- [ ] **Step 3: Update the fetch call site in `step6502`**

Replace:
```cpp
	// Normal Instruction Fetch
	opcode = fetch_cycle(PC++);
```
with:
```cpp
	// Normal Instruction Fetch
	opcode = read_cycle(PC++);
```

- [ ] **Step 4: Build and run the existing unit test — must still pass (rename is transparent)**

Run the build/run command above.
Expected: `test_cycle_accuracy: ALL PASS`

---

## Task 2: Bus-trace harness + convert load/compare/logic data reads

**Files:**
- Modify: `tests/test_cycle_accuracy.cpp` (add trace harness + failing test)
- Modify: `cpu_6502.cpp` (convert the data read in 12 instructions)

- [ ] **Step 1: Add the bus-trace harness and a failing immediate-mode test**

Add near the top of `tests/test_cycle_accuracy.cpp`, after the existing `read_tab`/`write_tab` definitions:
```cpp
// --- Phase 2 bus-trace harness: record the world-cycle of each memory access ---
struct Access { int cycle; uint16_t addr; char rw; };
static Access g_trace[64];
static int    g_trace_n = 0;
static int    g_cycle = 0;
static bool   clk_hook(void*) { g_cycle++; return true; }   // advance world, never stall

static uint8_t trace_read(unsigned int a, MemoryReadByte*) {
    if (g_trace_n < 64) g_trace[g_trace_n++] = { g_cycle, (uint16_t)a, 'R' };
    return g_mem[a & 0xFFFF];
}
static void trace_write(unsigned int a, unsigned char v, MemoryWriteByte*) {
    if (g_trace_n < 64) g_trace[g_trace_n++] = { g_cycle, (uint16_t)a, 'W' };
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
```
And call it from `main()` (add `test_trace_imm_read();` after `test_ba_stall_on_read();`).

- [ ] **Step 2: Build and run — the trace test must FAIL**

Run the build/run command.
Expected: `FAIL: LDA #imm operand read on cycle 2` (today `lda6502` reads via `get6502memory` with no tick, so the read is recorded at cycle 1).

- [ ] **Step 3: Convert the data read in the 12 load/compare/logic instructions**

In `cpu_6502.cpp`, change `get6502memory(savepc)` to `read_cycle(savepc)` in each of these instruction bodies. Apply each replacement exactly:

```cpp
// lda6502:   A = get6502memory(savepc);            -> A = read_cycle(savepc);
// ldx6502:   X = get6502memory(savepc);            -> X = read_cycle(savepc);
// ldy6502:   Y = get6502memory(savepc);            -> Y = read_cycle(savepc);
// ora6502:   A |= get6502memory(savepc);           -> A |= read_cycle(savepc);
// eor6502:   A ^= get6502memory(savepc);           -> A ^= read_cycle(savepc);
// and6502:   value = get6502memory(savepc);        -> value = read_cycle(savepc);
// bit6502:   value = get6502memory(savepc);        -> value = read_cycle(savepc);
// cmp6502:   value = get6502memory(savepc);        -> value = read_cycle(savepc);
// cpx6502:   value = get6502memory(savepc);        -> value = read_cycle(savepc);
// cpy6502:   value = get6502memory(savepc);        -> value = read_cycle(savepc);
// adc6502:   const uint8_t m = get6502memory(savepc); -> const uint8_t m = read_cycle(savepc);
// sbc6502:   const uint8_t m = get6502memory(savepc); -> const uint8_t m = read_cycle(savepc);
```

**CAUTION — do not global-replace.** `and6502`, `bit6502`, `cmp6502`, `cpx6502`, `cpy6502` all contain the identical line `value = get6502memory(savepc);` — and so do the RMW instructions `asl6502`, `lsr6502`, `rol6502`, `ror6502`, which are **out of scope this increment** (they need dummy-write-back handling). Edit only the 12 named functions, matching on each surrounding function body so the RMW ones are left untouched. `trb6502`/`tsb6502` use `uint8_t v = get6502memory(savepc);` (different) and are also left alone.

- [ ] **Step 4: Build and run — immediate test passes; existing tests still pass**

Run the build/run command.
Expected: `test_cycle_accuracy: ALL PASS` (the immediate operand read is now on cycle 2; cycle-count and parity tests unaffected because the value read is unchanged).

---

## Task 3: Convert `zp` and `abs` operand fetches

**Files:**
- Modify: `cpu_6502.cpp` (`zp6502`, `abs6502`)
- Modify: `tests/test_cycle_accuracy.cpp` (add zp/abs placement tests)

- [ ] **Step 1: Add failing zp/abs placement tests**

Add to `tests/test_cycle_accuracy.cpp` and call both from `main()`:
```cpp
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
```

- [ ] **Step 2: Build and run — both new tests FAIL**

Expected: `FAIL: LDA $zp data read on cycle 3` and `FAIL: LDA $abs data read on cycle 4` (today the operand fetches don't tick, so the data read lands on cycle 2).

- [ ] **Step 3: Convert `zp6502` and `abs6502`**

In `cpu_6502.cpp`, replace:
```cpp
void cpu_6502::zp6502()
{
	savepc = get6502memory(PC++);
}
```
with:
```cpp
void cpu_6502::zp6502()
{
	savepc = read_cycle(PC++);
}
```
and replace:
```cpp
void cpu_6502::abs6502()
{
	savepc = get6502memory(PC) | (get6502memory(PC + 1) << 8);
	PC += 2;
}
```
with:
```cpp
void cpu_6502::abs6502()
{
	uint8_t lo = read_cycle(PC);
	uint8_t hi = read_cycle(PC + 1);
	savepc = lo | (hi << 8);
	PC += 2;
}
```

- [ ] **Step 4: Build and run — all pass**

Expected: `test_cycle_accuracy: ALL PASS`

---

## Task 4: Convert store data writes

**Files:**
- Modify: `cpu_6502.cpp` (`sta6502`, `stx6502`, `sty6502`, `stz6502`)
- Modify: `tests/test_cycle_accuracy.cpp` (add store placement tests)

- [ ] **Step 1: Add failing store-write placement tests**

Add to `tests/test_cycle_accuracy.cpp` and call from `main()`:
```cpp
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
```

- [ ] **Step 2: Build and run — both store tests FAIL**

Expected: `FAIL: STA $abs write on cycle 4` and `FAIL: STA $zp write on cycle 3` (today the store writes via `put6502memory` with no tick → recorded one cycle early).

- [ ] **Step 3: Convert the store writes**

In `cpu_6502.cpp`, apply each replacement:
```cpp
// sta6502:   put6502memory(savepc, A);    -> write_cycle(savepc, A);
// stx6502:   put6502memory(savepc, X);    -> write_cycle(savepc, X);
// sty6502:   put6502memory(savepc, Y);    -> write_cycle(savepc, Y);
// stz6502:   put6502memory(savepc, 0);    -> write_cycle(savepc, 0);
```

- [ ] **Step 4: Build and run — all pass**

Expected: `test_cycle_accuracy: ALL PASS`

---

## Task 5: Full-system regression

- [ ] **Step 1: Run the whole suite**

Run (from `C:\Source2026\C64Emu`):
```
tests\run_tests.bat
```
Expected: `ALL TESTS PASSED` — the full-system KERNAL ↔ 1541 DOS diagnostics (`diag_system`, `diag_dir`, `diag_iec`, `diag_swap`, `diag_save`) still pass. The reads/writes of common instructions now land on their true cycle while functional behavior is preserved.

- [ ] **Step 2: Interactive smoke (optional)**

Launch the emulator; confirm boot to READY and a known-good `.d64` `LOAD"$",8` lists/loads. (Fastloader fixes require the indexed/RMW/branch increments + Phase 3 drive work.)

---

## Done criteria (Phase 2 increment 1)

- `test_cycle_accuracy.exe` passes, including the new trace tests: LDA #imm read@2, LDA $zp read@3, LDA $abs read@4, STA $abs write@4, STA $zp write@3.
- `run_tests.bat` → `ALL TESTS PASSED`.
- Immediate/zp/abs load/compare/logic/store accesses are cycle-exact; all other modes remain total-correct via the leftover-lump, ready for the next increment.
