# Cycle-Accurate 6502 — Phase 0 + Phase 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add an opt-in per-cycle bus-tick hook to `cpu_6502`, convert the opcode fetch to it, and invert the C64 main loop so the CPU drives the world one cycle at a time — all behavior-neutral, so nothing regresses.

**Architecture:** A nullable `CycleCallback` gates a new code path. When set, `step6502()` calls the hook once per CPU cycle (fetch via `fetch_cycle`, remaining cycles via a trailing `idle_cycle` "lump") and honors a bus-available return for VIC bad-line stalls. When unset, the core behaves exactly as today (AAE arcade / NES untouched). The C64 registers `C64Bus::world_tick` as the hook; `execute_frame` collapses to "step the CPU until the VIC says the frame is done."

**Tech Stack:** C++17, MSVC (`cl.exe`), existing `tests/` harness (`run_tests.bat`, standalone `cl` builds, return-code = pass/fail).

**Reference:** Design spec at [docs/superpowers/specs/2026-06-19-cycle-accurate-6502-design.md](../specs/2026-06-19-cycle-accurate-6502-design.md).

**Note on line numbers:** ranges below are from the current core; locate by symbol name (the C64Emu copy is drifted ~35 lines from the standalone). All edits are in `C:\Source2026\C64Emu\`.

---

## File Structure

- `cpu_6502.h` — add the hook typedef, setter, private members (`cycle_cb`, `cycle_user`, `cycles_emitted`), and the three cycle primitives.
- `cpu_6502.cpp` — implement primitives; convert the opcode fetch; add the leftover-lump in `step6502()`.
- `commodore64.h` / `commodore64.cpp` — add `frame_done`, `world_tick()`, register the hook, rewrite `execute_frame()`.
- `tests/test_cycle_accuracy.cpp` — new standalone unit test for the core mechanism.
- `tests/run_tests.bat` — add a `build_run` line for the new test.

---

## Task 0 (Phase 0): Establish the failing baseline — OPTIONAL, skip if confident

**Files:** none (manual run).

- [ ] **Step 1: Pick one failing title and record the symptom.** Launch the emulator on a known-failing protected/fastloader title from `x64\Release\games\` (e.g. an ESI crack per README "Known Issues"). Note exactly how it fails (hangs at load, garbled, resets) and the C64/drive PCs if visible. This title becomes the **acceptance target** for Phase 3.

- [ ] **Step 2: Confirm the hypothesis is timing, not GCR.** In a scratch run, log writes to `$DD00` (CIA2 PRA = serial CLK/DATA out) with the executing instruction's start PC. Observe that every serial write is applied at the instruction's *first* cycle (the `cpu_debt` bunching). If instead the failure is in GCR/track timing (drive never produces bytes), **stop and revisit the spec** — the CPU conversion won't fix that.

> If you already trust the diagnosis (you reported it as timing), skip Task 0 and start at Task 1.

---

## Task 1: Failing unit test for the cycle hook

**Files:**
- Create: `tests/test_cycle_accuracy.cpp`

- [ ] **Step 1: Write the failing test**

```cpp
// tests/test_cycle_accuracy.cpp
// Unit tests for the opt-in cycle-accurate hook in cpu_6502.
// Build: see tests\run_tests.bat (compiles with cpu_6502.cpp + sys_log.cpp).
// NOTE: do not end a // comment line with a backslash -- it continues the
// comment onto the next line and would eat the #include below.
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

int main() {
    test_hook_off_silent();
    test_hook_counts_cycles();
    if (g_fail) { std::printf("test_cycle_accuracy: FAILURES\n"); return 1; }
    std::printf("test_cycle_accuracy: ALL PASS\n");
    return 0;
}
```

- [ ] **Step 2: Run test to verify it fails (does not compile)**

Run (from `C:\Source2026\C64Emu`, in an MSVC dev shell — see `tests/run_tests.bat` for `vcvars64.bat`):
```
cl /nologo /std:c++17 /EHsc /I. tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp /Fe:tests\test_cycle_accuracy.exe /Fo:tests\
```
Expected: COMPILE ERROR — `set_cycle_callback` is not a member of `cpu_6502`.

---

## Task 2: Implement the hook, primitives, fetch conversion, and leftover-lump

**Files:**
- Modify: `cpu_6502.h` (class `cpu_6502`)
- Modify: `cpu_6502.cpp` (`step6502`)

- [ ] **Step 1: Add the public hook API to `cpu_6502.h`**

Add right after the `set_6510_port_callback` setter (near the `PortCallback` block):
```cpp
    // -------------------------------------------------------------------------
    // Cycle-accurate mode (opt-in).
    // The hook advances the rest of the machine by one cycle. It returns true
    // if the bus is available to the CPU this cycle, false if the CPU is stalled
    // (e.g. VIC bad line) and a *read* must wait. Writes/idle cycles ignore the
    // return. When the hook is null the core runs in legacy atomic mode and
    // behaves exactly as before (AAE arcade / NES path).
    // -------------------------------------------------------------------------
    typedef bool (*CycleCallback)(void* user);
    void set_cycle_callback(CycleCallback cb, void* user) { cycle_cb = cb; cycle_user = user; }
```

- [ ] **Step 2: Add the private state and primitive declarations to `cpu_6502.h`**

In the `private:` section, near the other CPU-internal state:
```cpp
    // Cycle-accurate mode state
    CycleCallback cycle_cb = nullptr;
    void*         cycle_user = nullptr;
    int           cycles_emitted = 0;   // explicit cycle primitives spent this instruction

    inline uint8_t fetch_cycle(uint16_t addr); // opcode/operand fetch (readop) + 1 cycle
    inline void    idle_cycle();               // internal/dummy cycle (no useful bus access)
```

- [ ] **Step 3: Implement the primitives in `cpu_6502.cpp`**

Add just above `step6502()`:
```cpp
// Fetch one byte from the instruction stream and consume one CPU cycle.
// In cycle-accurate mode the world advances first (advance-then-access).
// (Phase 1: no BA stall yet — added in Task 4.)
inline uint8_t cpu_6502::fetch_cycle(uint16_t addr)
{
    if (cycle_cb) { cycle_cb(cycle_user); cycles_emitted++; }
    return readop(addr);
}

// Consume one CPU cycle with no externally-meaningful bus access.
inline void cpu_6502::idle_cycle()
{
    if (cycle_cb) { cycle_cb(cycle_user); cycles_emitted++; }
}
```

- [ ] **Step 4: Convert the opcode fetch and add the leftover-lump in `step6502()`**

In `step6502()` (around lines 854-903): add `cycles_emitted = 0;` next to `clockticks6502 = 0;`. Change the opcode fetch from `opcode = readop(PC++);` to `opcode = fetch_cycle(PC++);`. Then, immediately after `clockticks6502 += ticks[opcode];`, insert the lump:
```cpp
    clockticks6502 += ticks[opcode];

    // Cycle-accurate mode: emit any cycles of this instruction not yet spent
    // explicitly, as a trailing lump. Un-converted instructions lump entirely
    // here -> behavior-identical to legacy. BA-stall ticks (Task 4) are extra
    // and are intentionally NOT subtracted from this budget.
    if (cycle_cb) {
        int leftover = clockticks6502 - cycles_emitted;
        for (int i = 0; i < leftover; ++i) idle_cycle();
    }

    clocktickstotal += clockticks6502;
```

- [ ] **Step 5: Run the test to verify it passes**

Run:
```
cl /nologo /std:c++17 /EHsc /I. tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp /Fe:tests\test_cycle_accuracy.exe /Fo:tests\ && tests\test_cycle_accuracy.exe
```
Expected: `test_cycle_accuracy: ALL PASS`

- [ ] **Step 6: Commit** (skip if not a git repo)
```
git add cpu_6502.h cpu_6502.cpp tests/test_cycle_accuracy.cpp
git commit -m "feat(cpu): opt-in per-cycle hook + opcode-fetch tick + leftover lump"
```

---

## Task 3: Behavior-parity test (hook-on must equal hook-off)

**Files:**
- Modify: `tests/test_cycle_accuracy.cpp`

- [ ] **Step 1: Add the parity test**

Add this function and call it from `main()` before the summary:
```cpp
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
```

- [ ] **Step 2: Run and verify it passes**

Run:
```
cl /nologo /std:c++17 /EHsc /I. tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp /Fe:tests\test_cycle_accuracy.exe /Fo:tests\ && tests\test_cycle_accuracy.exe
```
Expected: `test_cycle_accuracy: ALL PASS`

- [ ] **Step 3: Commit** (skip if not a git repo)
```
git add tests/test_cycle_accuracy.cpp
git commit -m "test(cpu): hook-on/hook-off behavior parity"
```

---

## Task 4: BA-stall on reads

**Files:**
- Modify: `tests/test_cycle_accuracy.cpp`
- Modify: `cpu_6502.cpp` (`fetch_cycle`)

- [ ] **Step 1: Write the failing stall test**

Add this function and call it from `main()`:
```cpp
// A hook that reports the bus UNAVAILABLE for the first `stall_n` calls of the
// run, then available. A stalled read must re-tick the world until the bus frees.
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
```

- [ ] **Step 2: Run to verify it fails**

Run the build+run command. Expected: FAIL `stall: world advanced base + 3 stall cycles` (current `fetch_cycle` ticks once and ignores the return, so `g_stall_calls == 2`).

- [ ] **Step 3: Add the stall loop to `fetch_cycle`**

In `cpu_6502.cpp`, change `fetch_cycle`:
```cpp
inline uint8_t cpu_6502::fetch_cycle(uint16_t addr)
{
    if (cycle_cb) {
        // Advance the world; a read stalls while the bus is unavailable (BA low).
        while (!cycle_cb(cycle_user)) { /* CPU frozen: world advances, read waits */ }
        cycles_emitted++;
    }
    return readop(addr);
}
```

- [ ] **Step 4: Run to verify it passes**

Run the build+run command. Expected: `test_cycle_accuracy: ALL PASS`

- [ ] **Step 5: Commit** (skip if not a git repo)
```
git add cpu_6502.cpp tests/test_cycle_accuracy.cpp
git commit -m "feat(cpu): BA-stall reads until bus available"
```

- [ ] **Step 6: Register the test in `run_tests.bat`**

After the VIA smoke-test line (`call :build_run test_via6522 ...`), add:
```bat
REM --- 6502 cycle-accurate hook unit tests --------------------------------------
call :build_run test_cycle_accuracy "tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp"
```
Then commit:
```
git add tests/run_tests.bat
git commit -m "test: wire test_cycle_accuracy into run_tests.bat"
```

---

## Task 5: Invert the C64 main loop (register the hook)

**Files:**
- Modify: `commodore64.h` (`C64Bus`)
- Modify: `commodore64.cpp` (`execute_frame`, add `world_tick`, register hook)

- [ ] **Step 1: Add `frame_done` and the `world_tick` declaration to `commodore64.h`**

In `class C64Bus`, near `bool execute_cycle(); void execute_frame();`:
```cpp
    bool frame_done = false;
    bool world_tick();                  // advance everything except the CPU by 1 cycle; returns bus-available
    static bool cpu_cycle_thunk(void* user) { return static_cast<C64Bus*>(user)->world_tick(); }
```

- [ ] **Step 2: Implement `world_tick` in `commodore64.cpp`**

Add next to `execute_cycle()` (it is the body of `execute_cycle()` plus the per-cycle drive/IEC tail currently in `execute_frame`):
```cpp
bool C64Bus::world_tick() {
    bool fc = vic.execute_cycle();
    cia1.execute_cycle();
    cia2.execute_cycle();
    if (fc) { cia1.tod_tick(); cia2.tod_tick(); frame_done = true; }

    int16_t sample = sid.clock();
    audio_accumulator += sample; audio_samples_count++;
    sample_cycle_accumulator += 1.0f;
    if (sample_cycle_accumulator >= cycles_per_sample) {
        sample_cycle_accumulator -= cycles_per_sample;
        if (audio_samples_count > 0)
            audio_buffer.push_back((int16_t)(audio_accumulator / audio_samples_count));
        audio_accumulator = 0; audio_samples_count = 0;
    }

    if (drive_mode == DRIVE_LLE) {
        drive_clock_accum += 1000000;
        while (drive_clock_accum >= cpu_freq) { drive_clock_accum -= cpu_freq; drive_lle.tick(); }
        sync_iec_to_cia2();
    }
    return !vic.is_ba_low();   // false -> CPU read stalls this cycle
}
```

- [ ] **Step 3: Register the hook where the CPU is attached**

In `commodore64.cpp`, in `C64System::init`, immediately after `bus.cpu = cpu;` (line ~1436, just below `cpu = new cpu_6502(bus.ram, read_handlers, write_handlers, 0xFFFF, 0, CPU_6510);` at ~1434), add:
```cpp
    bus.cpu->set_cycle_callback(&C64Bus::cpu_cycle_thunk, &bus);
```
(Only the C64 main CPU gets the hook. The drive CPU at `c1541_lle.cpp:24` is left on its legacy `cpu_debt` model until Phase 3.)

- [ ] **Step 4: Rewrite `execute_frame` to let the CPU drive**

Replace the body of `C64Bus::execute_frame()` (lines ~668-733) with:
```cpp
void C64Bus::execute_frame() {
    audio_buffer.clear();
    frame_done = false;

    while (!frame_done) {
        // HLE drive trap: simulate KERNAL overhead by advancing the world, no CPU step.
        if (drive_mode == DRIVE_HLE && cpu && disk.check_traps()) {
            for (int i = 0; i < 30 && !frame_done; ++i) world_tick();
            continue;
        }
        // The CPU drives the world: step6502() calls world_tick once per cycle
        // (and spins it during BA stalls). The frame ends when the VIC says so.
        cpu->step6502();
    }
}
```
(`C64Bus::execute_cycle()` is now unreferenced — leave it in place; it is harmless and may be removed in a later cleanup. The `cpu_debt` member is likewise unused by the C64 path now.)

- [ ] **Step 5: Build the full emulator test suite and verify no regression**

Run:
```
tests\run_tests.bat
```
Expected: `ALL TESTS PASSED` — in particular `diag_system`, `diag_iec`, and `diag_dir` (real KERNAL ↔ real 1541 DOS over IEC) still pass, proving the loop inversion is behavior-neutral.

- [ ] **Step 6: Smoke-test interactively**

Launch the emulator; confirm it boots to READY, BASIC works, and a known-good `.d64` still `LOAD"$",8` lists and loads. (No fastloader fix expected yet — that is Phase 2/3.)

- [ ] **Step 7: Commit** (skip if not a git repo)
```
git add commodore64.h commodore64.cpp
git commit -m "feat(c64): CPU drives per-cycle world_tick; frame ends on VIC boundary"
```

---

## Done criteria (Phase 0 + 1)

- `tests\test_cycle_accuracy.exe` passes (hook off silent; cycle counts exact; behavior parity; BA stall).
- `tests\run_tests.bat` → `ALL TESTS PASSED` (full-system diags unchanged).
- Emulator boots and runs as before. No behavior change yet — the infrastructure is in place for Phase 2 (convert the C64 CPU instruction set) to start moving real accesses onto their true cycles.
