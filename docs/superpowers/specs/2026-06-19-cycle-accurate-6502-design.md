# Cycle-Accurate 6502 Core — Design

**Date:** 2026-06-19
**Status:** Approved (pre-implementation)
**Author:** ccottrill14@gmail.com + Claude

## Goal

Make the shared `cpu_6502` core **truly cycle accurate**: every memory access
(read, write, and the normally-invisible dummy accesses) lands on its exact cycle
within an instruction, and the CPU can be stalled mid-instruction by the VIC-II.

**Primary motivation:** fastloaders and copy-protected titles fail because the
C64↔1541 serial handshake is mis-timed. This is the CPU-core piece that the
already-approved C1541 LLE design ([2026-06-08-c1541-lle-design.md](2026-06-08-c1541-lle-design.md))
depends on — that spec locked *"cycle-exact lockstep ... with the IEC lines
exchanged every cycle,"* which is impossible while the CPU executes whole
instructions atomically.

## Root cause (confirmed by inspection)

Both 6502s perform an entire instruction's memory accesses in a single cycle,
then idle:

- **C64 CPU** — `cpu_debt = cpu->step6502()` runs the whole instruction, then the
  bus pays down `N-1` idle cycles ([commodore64.cpp:712-715](../../../commodore64.cpp)).
- **Drive CPU** — identical `cpu_debt` model, *"amortize one CPU instruction"*
  ([c1541_lle.cpp:144-145](../../../c1541_lle.cpp), [c1541_lle.h:84](../../../c1541_lle.h)).

The IEC bus is a correct wired-OR exchanged every cycle ([iec_bus.h](../../../iec_bus.h)),
but the **values** it carries only change on instruction-boundary cycles, because
that is the only time either CPU touches its serial port (CIA2 on the C64, VIA1
on the drive). A fastloader that times a CLK/DATA handshake to the cycle sees
transitions land up to ~6 cycles early on both ends. **Phase 0 confirms this is
the divergence on a real failing title before the full conversion is committed.**

## Scope decisions (locked)

- **Opt-in, non-breaking.** A `cycle_cb` hook gates cycle-accurate behavior. With
  no hook registered, `step6502()` behaves exactly as today (atomic, `ticks[]`,
  optional `timer_update`). **AAE arcade and NES are untouched.** Klaus/Lorenz
  parity is preserved in both modes throughout.
- **Where:** implement in `C:\Source2026\C64Emu\cpu_6502.*` (validated against the
  real machine); back-port to the standalone `C:\Source2026\cpu_6502` core once
  stable. The standalone and C64Emu copies have drifted (~35 lines); the back-port
  reconciles only the hook-related additions.
- **φ ordering:** **advance-then-access** — one hook call advances the rest of the
  machine for the cycle (VIC φ1), then the CPU applies its access (φ2). Reads see
  post-φ1 chip state; writes become visible next cycle. This is the single tuning
  lever and lives only in the cycle primitives.
- **Interleave target:** **cycle-exact lockstep (2A)** between the two CPUs, as the
  LLE spec already locked. **2B (drive resync-on-IEC-event)** is an intermediate
  validation checkpoint, not a separate end state.
- **Reference only:** VICE (`svn-mirror-r46133`, incl. `viciisc`) is read for
  understanding and trace comparison. No GPL code is copied.

## Mechanism (CPU core)

### The hook
```cpp
typedef void (*CycleCallback)(void* user);   // advance the rest of the machine by 1 cycle
void set_cycle_callback(CycleCallback cb, void* user);
```
`cycle_cb == nullptr` → cycle-accurate mode OFF (today's behavior). Non-null →
ON: all bus activity routes through the cycle primitives.

### Cycle primitives
Each advances the world exactly one cycle (calls the hook), then performs its bus
action; each increments a per-instruction `cycles_emitted` counter.

| Primitive | Action | BA stall? |
|---|---|---|
| `read_cycle(addr)` | tick world → `get6502memory(addr)` | **yes** — if `is_ba_low()`, re-tick until the bus frees, then read |
| `write_cycle(addr,v)` | tick world → `put6502memory(addr,v)` | no — the 6502 always completes writes |
| `idle_cycle()` | tick world (internal-op / dummy cycle) | n/a |

### Leftover-lump rule (incremental safety)
`step6502()` still computes the authoritative `total = ticks[opcode] + penalties`.
After the instruction body it emits `total − cycles_emitted` trailing ticks.
An un-converted instruction emits 0 explicit cycles → lumps entirely at the end →
**behavior-identical to today**. As each instruction is converted, its accesses
move to their true cycles and the trailing lump shrinks to 0. Totals are always
`ticks[opcode]`, so the test suites never regress mid-migration.

### BA stall accounting
BA-stall ticks are **extra world-advances on top of `total`** (a bad line
legitimately lengthens an instruction). `read_cycle` re-ticks the world while
`is_ba_low()`, then reads. Writes are never stalled. In cycle-accurate mode
`step6502()` returns total world-ticks caused (instruction cycles + stalls) for
debug/compat; pacing is done by the hook itself.

### Single-cycle stepping (enables 2A)
For the drive (a slaved co-processor pumped one cycle per `C1541::tick()`), the
core also exposes the ability to **advance exactly one cycle and suspend
mid-instruction**, retaining instruction state between calls. Built on the same
`read_cycle`/`write_cycle` primitives. Until this lands, the drive uses 2B.

## Integration (C64 + drive)

### C64 loop inversion
The CPU becomes master; the bus is slaved via the hook. One function advances
everything-except-the-CPU by one C64 cycle:

```cpp
void C64Bus::world_tick() {   // = today's execute_cycle() body + the drive/IEC tail of execute_frame()
    bool fc = vic.execute_cycle();
    cia1.execute_cycle(); cia2.execute_cycle();
    if (fc) { cia1.tod_tick(); cia2.tod_tick(); frame_done = true; }
    sid.clock(); /* + audio accumulation */
    // drive ratio sub-clock + IEC exchange
}
```
`world_tick` is the CPU's `cycle_cb`. `execute_frame()` collapses to:
```cpp
while (!frame_done) {
    if (drive_mode == DRIVE_HLE && cpu && disk.check_traps()) continue;  // HLE trap → per-instruction
    cpu->step6502();   // calls world_tick once per cycle, incl. BA stalls
}
```
The frame is now defined by the VIC boundary, not a `cycles_per_frame` count;
BA stalls extend the frame automatically.

### Two-CPU interleave
- **2B (checkpoint):** drive stays instruction-stepped but is caught up to the
  C64's current cycle immediately before any IEC-relevant access on either side
  (C64 touches CIA2 serial; drive touches VIA1 serial). Close in tight loops;
  not sub-instruction-perfect on the drive.
- **2A (target):** drive advanced exactly one drive-cycle at a time from inside
  `world_tick` at the clock ratio (`drive_clock_accum += 1e6; while (>=cpu_freq) drive.tick();`),
  exchanging IEC each drive-cycle, using single-cycle stepping. The drive's
  `tick()` already exchanges IEC every cycle — this is the missing core capability.

## Conversion catalogue

### Cycle templates (convert by template, not per-opcode)
| Mode / class | Cycle shape (each = one `*_cycle`) |
|---|---|
| Implied / A (2) | fetch op · **dummy read** PC+1 |
| Immediate (2) | fetch op · read operand |
| ZP read (3) | op · read zpaddr · read [zp] |
| ZP,X/Y read (4) | op · read zpaddr · **dummy read** [zp] · read [zp+i] |
| Abs read (4) | op · read lo · read hi · read [addr] |
| Abs,X/Y read (4+1) | … · **dummy read** [wrong page] *(if crossed)* · read [addr] |
| (zp,X) (6) / (zp),Y (5+1) | pointer fetches + optional page-cross dummy + read |
| **RMW** (5/6/7) | … read [addr] · **dummy write old** · write new |
| **Store** (abs,X/Y always +1) | … · **dummy read** [wrong page] · write [addr] *(no shortcut)* |
| Branch (2/3/4) | op · read offset · *(taken:* dummy opcode fetch *)* · *(crossed:* +1 *)* |
| Stack / JSR / RTS / RTI / BRK | fixed dummy-read + push/pull sequences |

Bold cycles are invisible today and observable by I/O.

### Conversion order (high-leverage → low; serial path first)
1. Opcode fetch (universal cycle 1).
2. Addressing-mode operand fetches (shared cycles 2–3).
3. **Final data read/write** of load/store/compare/logic — CIA2/VIC accesses live
   here; this is the serial-handshake payoff.
4. RMW dummy-write-back.
5. Index / page-cross dummy reads (penalty cycle as a real dummy access).
6. Branches, stack ops, JSR/RTS/RTI/BRK.
7. Per-cycle IRQ/NMI sampling (replaces the boundary check; yields "IRQ
   recognized if asserted ≥2 cycles before instruction end").

Steps 1–3 get the serial path essentially correct; 4–7 complete fidelity.

## Verification

- **No-regression gate:** Klaus + Lorenz/64doc via `tests/`, in **both** modes
  (hook-off = AAE/NES path; hook-on). Totals must be identical.
- **Acceptance:** the concrete failing titles from `games/` (ESI fastloader
  cracks, the protections). Pass = loads/runs. The real success criterion.
- **Gold-standard (optional rigor):** emit a per-cycle bus trace
  (`cycle, addr, R/W, val`) and diff against VICE for the same run.
- **AAE/NES smoke:** standalone hook-off build — Major Havoc / Missile Command /
  NES unchanged.

## Phases

- **Phase 0 — Confirm root cause (small).** One failing title; log the cycle
  offset between instruction start and the real CIA2/VIA serial access. Go if
  bunching is the divergence; pivot if it is GCR/VIA timing.
- **Phase 1 — Infrastructure, behavior-neutral.** Hook + primitives +
  leftover-lump + BA-stall (gated on `hook != null`); convert only the opcode
  fetch; wire C64 `world_tick` + loop inversion. Gate: Klaus passes, games run
  identically.
- **Phase 2 — Convert the C64 main CPU** in the order above; Klaus + games after
  each group.
- **Phase 3 — Drive cycle-accurate (2B).** Converted core powers the drive CPU
  automatically; add resync-on-IEC-event. Run acceptance titles.
- **Phase 4 — Lockstep (2A).** Add single-cycle stepping; advance the drive one
  cycle at a time inside `world_tick`. This realizes the LLE spec's locked
  cycle-exact lockstep. Run acceptance titles.
- **Back-port** to standalone `cpu_6502`, preserving hook-off parity.

## Non-goals / out of scope

- Bit-level G64/NIB protections (RapidLok, V-Max, weak bits) — consistent with the
  LLE spec's GCR-only scope.
- Sub-cycle (half-cycle / φ-granular) VIC effects beyond register-write placement.
- Rewriting the core as a full state machine where one call = one cycle for the
  *master* path; the master keeps linear instruction code + per-cycle hook.

## Risks / open questions

- **φ-ordering correctness** for CIA read/write same-cycle edge cases (timer
  read-vs-decrement). Tunable in one place; revisit if a specific test fails.
- **Single-cycle suspension cost.** Retaining mid-instruction state for 2A is the
  largest piece; deferred behind 2B until acceptance titles prove it necessary.
- **Phase 0 may pivot the plan** if the real divergence is drive GCR/VIA timing
  rather than CPU bunching.
