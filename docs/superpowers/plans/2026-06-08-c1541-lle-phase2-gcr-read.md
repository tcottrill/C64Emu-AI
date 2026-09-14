# C1541 LLE — Plan 2 of N: GCR read path (real directory + file load)

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:subagent-driven-development to execute task-by-task. Steps use checkbox (`- [ ]`).

**Goal:** Give the emulated 1541 a working disk: encode a mounted `.d64` to GCR on the fly under a moving head, wired to VIA2, so the real DOS reads it. End state: `LOAD"$",8` lists a real directory and `LOAD"*",8,1` loads a program — over the real serial bus, no HLE.

**Architecture:** A `GCRDisk` owns the `.d64` and, per head track, builds a GCR byte image of that track (sync + header + gap + data + gap per sector). A rotation pointer advances one GCR byte every *N* drive cycles (N from the track's density zone). Each byte: latch into VIA2 PA, pulse BYTE-READY (sets the drive CPU's V flag via the SO pin **and** VIA2 CA1), and assert SYNC (PB7=low) while over sync marks — but only when the controller has byte-ready enabled (VIA2 CA2 mode) and is in read mode (CB2). The head track is moved by VIA2's stepper bits; motor/LED/density/write-protect are PB. Read-only this plan; GCR write-back is a later plan.

**Tech stack:** C++17, MSVC. Builds on Plan 1 (`c1541_lle`, `via6522`, `iec_bus`). Reference (read-only, GPL — do not copy): Pi1541 `gcr.cpp`, `Drive.cpp`.

**Scope:** READ path only. No write-back, no idle-skip, no fastloader-specific tuning (those are later plans). 1:1 drive:C64 cycle ratio retained.

---

## Background facts (verified this session)

- **1541 VIA2 ($1C00) disk controller pin map:**
  - PA0-7: GCR data byte (read: byte under head; write: byte to head)
  - PB0,PB1: stepper-motor phase (head step; +1 phase = +1 half-track)
  - PB2: motor (spindle) on (1=on)
  - PB3: drive LED
  - PB4: write-protect sense (INPUT; 1=write-enabled / 0=protected — verify sense at bring-up)
  - PB5,PB6: density / bit-rate select (speed zone)
  - PB7: SYNC detected (INPUT; **0 while a sync mark is under the head**)
  - CA1: BYTE-READY (input pulse)
  - CA2: "byte ready enable" (SOE) — when active, byte-ready drives SO/V
  - CB2: read/write head mode (read mode for this plan)
- **Byte-ready → CPU:** the 1541 ties BYTE-READY to the 6502 **SO** pin → sets the **V flag** (`P |= 0x40`). The DOS reads with `BVC *` (wait V) / `CLV` / `LDA $1C01`. `cpu_6502::P` is public, so set/inspect V directly — no CPU core change.
- **Density → byte rate** (drive @ 1 MHz): zone 3 (tracks 1-17) ≈ **26** cycles/GCR-byte; zone 2 (18-24) ≈ 28; zone 1 (25-30) ≈ 30; zone 0 (31-35) ≈ 32. (From Pi1541 DENSITYn bytes/min ÷ 60 ÷ 1e6.)
- **D64 geometry:** sectors/track = 21 (1-17), 19 (18-24), 18 (25-30), 17 (31-35); 35 tracks = 683 sectors = 174848 bytes. Sector = 256 bytes.
- **GCR:** 4 data bytes → 5 GCR bytes via the standard 4-bit→5-bit table (no >2 consecutive zeros). A sync mark is ≥10 one-bits (encoded as $FF bytes).

## File structure

- **Create** `gcr_disk.h` / `gcr_disk.cpp` — `GCRDisk`: D64 load, per-track GCR build, head/rotation, density, SYNC, byte-ready timing. One clear responsibility: present the disk surface to VIA2.
- **Modify** `c1541_lle.h/.cpp` — own a `GCRDisk`; wire VIA2 (PB stepper/motor/density, PA data, CA1+SO byte-ready, PB7 SYNC); advance the head each `tick()`; `mount_d64()/unmount()`.
- **Modify** `commodore64.cpp/.h` — route `mount_d64` to the LLE drive when in LLE mode (keep HLE path for HLE mode).
- **Create** `tests/test_gcr.cpp` — GCR codec + sector-build unit tests.
- **Extend** `tests/diag_system.cpp` — mount a `.d64`, run `LOAD"$",8` equivalent, assert a real directory comes back.

---

## Task A: GCR 4↔5 codec

**Files:** Create `gcr_disk.h`, `gcr_disk.cpp` (codec portion); Test `tests/test_gcr.cpp`

- [ ] **A1: Write the failing round-trip test** — `tests/test_gcr.cpp`:
```cpp
#include "microtest.h"
#include "gcr_disk.h"
static void run_all() {
    uint8_t in[4] = {0x12, 0x34, 0x56, 0x78};
    uint8_t gcr[5] = {0};
    GCRDisk::encode4(in, gcr);              // 4 bytes -> 5 GCR bytes
    uint8_t out[4] = {0};
    GCRDisk::decode5(gcr, out);             // 5 GCR bytes -> 4 bytes
    for (int i = 0; i < 4; ++i) CHECK_EQ(out[i], in[i]);
    // GCR must never contain >2 consecutive zero bits across the 5 bytes:
    uint64_t bits = ((uint64_t)gcr[0]<<32)|((uint64_t)gcr[1]<<24)|((uint64_t)gcr[2]<<16)|((uint64_t)gcr[3]<<8)|gcr[4];
    int zrun = 0, maxz = 0;
    for (int b = 39; b >= 0; --b) { if ((bits>>b)&1) zrun=0; else { if(++zrun>maxz) maxz=zrun; } }
    CHECK(maxz <= 2);
}
TEST_MAIN()
```

- [ ] **A2: Run it, expect failure** (encode4/decode5 undefined). Build: add a `test_gcr` line to `run_tests.bat` (sources `tests\test_gcr.cpp gcr_disk.cpp sys_log.cpp`). Expected: compile error / link error.

- [ ] **A3: Implement the codec** in `gcr_disk.h` (static methods) + `gcr_disk.cpp`:
```cpp
// gcr_disk.h (codec part)
#pragma once
#include <cstdint>
#include <vector>
#include <string>
class GCRDisk {
public:
    // 4-bit nibble -> 5-bit GCR code (standard 1541 table).
    static const uint8_t GCR_ENCODE[16];
    static void encode4(const uint8_t in[4], uint8_t out[5]);   // 4 data -> 5 GCR
    static bool decode5(const uint8_t in[5], uint8_t out[4]);   // 5 GCR -> 4 data; false on bad code
};
```
```cpp
// gcr_disk.cpp (codec part)
#include "gcr_disk.h"
const uint8_t GCRDisk::GCR_ENCODE[16] = {
    0x0A,0x0B,0x12,0x13,0x0E,0x0F,0x16,0x17,
    0x09,0x19,0x1A,0x1B,0x0D,0x1D,0x1E,0x15
};
void GCRDisk::encode4(const uint8_t in[4], uint8_t out[5]) {
    uint8_t n[8] = { (uint8_t)(in[0]>>4),(uint8_t)(in[0]&15),
                     (uint8_t)(in[1]>>4),(uint8_t)(in[1]&15),
                     (uint8_t)(in[2]>>4),(uint8_t)(in[2]&15),
                     (uint8_t)(in[3]>>4),(uint8_t)(in[3]&15) };
    uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) bits = (bits<<5) | GCR_ENCODE[n[i]];  // 40 bits
    for (int i = 0; i < 5; ++i) out[i] = (uint8_t)(bits >> (32 - 8*i));
}
bool GCRDisk::decode5(const uint8_t in[5], uint8_t out[4]) {
    static int8_t dec[32]; static bool init=false;
    if(!init){ for(int i=0;i<32;++i)dec[i]=-1; for(int i=0;i<16;++i)dec[GCR_ENCODE[i]]=(int8_t)i; init=true; }
    uint64_t bits=0; for(int i=0;i<5;++i) bits=(bits<<8)|in[i];   // 40 bits
    uint8_t nib[8]; bool ok=true;
    for(int i=0;i<8;++i){ uint8_t code=(bits>>(35-5*i))&0x1F; int8_t d=dec[code]; if(d<0){ok=false;d=0;} nib[i]=(uint8_t)d; }
    for(int i=0;i<4;++i) out[i]=(nib[2*i]<<4)|nib[2*i+1];
    return ok;
}
```

- [ ] **A4: Run, expect pass.** `tests\run_tests.bat` → `test_gcr` 5 checks 0 failures. Add a few more vectors (all 16 nibbles) before finishing.

- [ ] **A5: Checkpoint** (no git).

---

## Task B: D64 load + per-track GCR build

**Files:** `gcr_disk.h/.cpp`; `tests/test_gcr.cpp`

- [ ] **B1: Failing test** — mount a `.d64`, build track 18 (directory track), assert it contains 19 sync marks and decodes back to the original sectors:
```cpp
// add to run_all(): requires env D64_PATH to a 35-track .d64 (174848 bytes)
const char* d = std::getenv("D64_PATH");
if (d) {
    GCRDisk disk;
    CHECK(disk.mount_d64(d));
    std::vector<uint8_t> trk = disk.build_track_gcr(18);   // 1-based track
    CHECK(trk.size() > 6000 && trk.size() < 8000);
    // header sync of sector 0 decodes to track=18:
    uint8_t sec0[256]; CHECK(disk.read_sector(18, 0, sec0));
}
```

- [ ] **B2: Run, expect fail.**

- [ ] **B3: Implement** in `gcr_disk.cpp` (add to the class): members `std::vector<uint8_t> image; bool mounted; uint8_t id1,id2;` and:
  - `bool mount_d64(const std::string&)` — read 174848 (or 196608) bytes into `image`; derive disk ID from track 18 sector 0 (BAM, bytes 0xA2/0xA3).
  - `static int sectors_per_track(int t)` — 21/19/18/17 by zone.
  - `static size_t d64_offset(int t,int s)` — sum of prior tracks × 256.
  - `bool read_sector(int t,int s,uint8_t out[256])` — copy from `image`.
  - `std::vector<uint8_t> build_track_gcr(int t)` — for each sector: emit 5×`$FF` (header sync); GCR-encode the 8-byte header block `{0x08, checksum=sec^trk^id2^id1, sec, trk, id2, id1, 0x0F, 0x0F}` → 10 GCR bytes; 9×`$55` gap; 5×`$FF` (data sync); GCR-encode 260-byte data block `{0x07, 256 data, checksum=XOR of 256, 0x00, 0x00}` → 325 GCR bytes; ~8×`$55` gap. (Use `encode4` over 4-byte groups; pad to multiples of 4.)

  Provide the exact checksum + block layout in the code (no placeholders). Header checksum = `sec ^ trk ^ id2 ^ id1`. Data checksum = XOR of the 256 data bytes.

- [ ] **B4: Run, expect pass** (with `D64_PATH` set to e.g. `x64/Release/Telengard.d64` if present, else SKIP).

- [ ] **B5: Checkpoint.**

---

## Task C: Head model — rotation, density, SYNC, byte-ready timing

**Files:** `gcr_disk.h/.cpp`

- [ ] **C1: Failing test** — over one "rotation" of track 18 at zone-2 timing, byte-ready fires ~ (track length) times and SYNC asserts during sync marks:
```cpp
// after mount: position head, step the surface, count byte-ready + observe sync
disk.set_track(18);
int bytes=0, syncs=0;
for (int c=0;c<200000;++c){ if(disk.tick_surface()){ bytes++; if(disk.sync_active()) syncs++; } }
CHECK(bytes > 100);     // bytes appeared at the density rate
CHECK(syncs > 0);       // sync marks seen
```

- [ ] **C2: Run, expect fail.**

- [ ] **C3: Implement** the head/rotation in `gcr_disk.cpp`:
  - Members: `int half_track; std::vector<uint8_t> cur_track_gcr; size_t head_pos; int cycle_accum; uint8_t cur_byte; bool byte_ready_strobe;`
  - `void set_track(int t)` / `void set_half_track(int ht)` — rebuild `cur_track_gcr = build_track_gcr(track)`; reset `head_pos`.
  - `static int cycles_per_byte(int track)` — 26/28/30/32 by zone.
  - `bool tick_surface()` — `if (++cycle_accum < cycles_per_byte(track)) return false; cycle_accum=0; cur_byte = cur_track_gcr[head_pos]; head_pos = (head_pos+1) % cur_track_gcr.size(); return true;` (returns true on a new byte = byte-ready).
  - `uint8_t current_byte() const { return cur_byte; }`
  - `bool sync_active() const` — true while `cur_byte == 0xFF` AND the previous byte was `0xFF` (a sync run). (Track the prior byte.)
  - Half-track stepping: only even half-tracks carry data (tracks 1..35 → half-track 2,4,...); odd half-tracks read an empty/garbage surface (return a no-sync filler). Keep simple: map `track = half_track/2`, clamp 1..35.

- [ ] **C4: Run, expect pass.**

- [ ] **C5: Checkpoint.**

---

## Task D: Wire VIA2 to the head in C1541

**Files:** `c1541_lle.h/.cpp`

- [ ] **D1:** Add a `GCRDisk disk;` member, `mount_d64()/unmount()` passthroughs, and head-stepping/motor state to `C1541`.

- [ ] **D2:** In `C1541::tick()`, after ticking VIA2, drive the disk surface and byte-ready. Exact logic (place AFTER `via2.tick()`, BEFORE the CPU step so V is set for the upcoming instruction):
```cpp
// --- VIA2 disk mechanism ---
uint8_t pb2 = via2.getPortBOutput();
bool motor = (pb2 & 0x04) != 0;          // PB2 spindle motor
// Head stepping: PB0..1 phase; +1 phase = +1 half-track, -1 = -1.
uint8_t phase = pb2 & 0x03;
if (phase != last_step_phase) {
    int d = ((phase - last_step_phase) & 3);
    if (d == 1) disk.step(+1); else if (d == 3) disk.step(-1);
    last_step_phase = phase;
}
disk.set_density((pb2 >> 5) & 0x03);     // PB5/PB6 density (informational; rate via track zone)

bool byte_ready = false;
if (motor && disk.mounted())
    byte_ready = disk.tick_surface();    // advances surface, true on new GCR byte

// Present data byte + SYNC to VIA2.
via2.setPortAInput(disk.current_byte());
uint8_t pbin = 0xFF;
if (disk.sync_active() && motor) pbin &= ~0x80;   // PB7 SYNC = low when sync under head
// (write-protect PB4: leave 1 = write-enabled for now)
via2.setPortBInput(pbin);

// Byte-ready -> VIA2 CA1 pulse + CPU SO (V flag), gated by "byte ready enable" (CA2 mode in PCR).
bool soe = via2_byte_ready_enabled();    // decode VIA2 PCR CA2 mode (see D3)
if (byte_ready && soe) {
    via2.setCA1(true); via2.setCA1(false);   // pulse CA1
    cpu->P |= 0x40;                          // set V (SO pin) -> DOS 'BVC' loop proceeds
}
```
Add members `uint8_t last_step_phase = 0;`. Verify `VIA6522` has `setPortAInput`; if not, add it (mirror `setPortBInput`).

- [ ] **D3:** Implement `via2_byte_ready_enabled()` — read VIA2 PCR (`via2.getPCR()`); CA2 output mode bits select "byte ready active". Per Pi1541, byte-ready is gated by the CA2 mode bit. Decode: `(pcr & 0x0E) == 0x0E` is CA2 manual-high; the DOS toggles CA2 to enable. **At bring-up, confirm the exact mode the DOS sets by tracing VIA2 PCR**; start with "enabled unless CA2 explicitly low". Document the chosen decode inline.

- [ ] **D4:** Route mount in `commodore64.cpp` — `C64System::mount_d64` (and the bus) should, when `drive_mode==DRIVE_LLE`, call `bus.drive_lle.mount_d64(path)`; otherwise the existing HLE `disk.mount_d64`.

- [ ] **D5:** Build full solution; confirm clean compile/link.

- [ ] **D6: Checkpoint.**

---

## Task E: Bring-up — real directory and file load

**Files:** `tests/diag_system.cpp` (extend); manual GUI

- [ ] **E1:** Extend the headless harness: mount a real `.d64` (`x64/Release/*.d64`) before the ML routine, and change the ML routine to `LOAD"$",8` (or read the directory via the command/data channel). Assert the returned bytes contain the disk name / a BASIC directory link structure (e.g. first bytes are a load address `$0401`).

- [ ] **E2:** Run headless. Expected: directory bytes returned (not a DOS error). If it stalls, use the same trace approach as Plan 1 (drive PC landmarks in the DOS disk-controller routines `$F4xx-$F5xx`, VIA2 PA/PB, byte-ready/V). Likely first issues: byte-ready enable decode (D3), SYNC sense, or density timing. Fix with evidence, one hypothesis at a time (systematic-debugging).

- [ ] **E3:** Manual GUI: `LOAD"$",8` then `LIST` → real directory; then `LOAD"*",8,1` / `RUN` a known `.d64` program (e.g. Telengard). Confirm it loads and runs.

- [ ] **E4:** Add the directory round-trip as a permanent regression in `run_tests.bat` (guarded by a `.d64` being present).

- [ ] **E5: Checkpoint.**

---

## Self-review / known soft spots (validate at bring-up, not assumed)

- **Byte-ready enable (CA2/PCR) decode** — exact DOS usage confirmed by trace in E2.
- **SYNC sense & gap lengths** — if header search fails, adjust sync-run detection and gap sizes; the DOS needs to find header then data sync reliably.
- **Write-protect (PB4) sense** — leave write-enabled; revisit with write-back plan.
- **Density timing** — 1:1 ratio + per-zone cycles/byte; if a fastloader later needs tighter timing, revisit (out of scope here).
- **Stepper direction** — confirm +phase = inward (higher track); flip if seeks go the wrong way.

## Definition of done (Plan 2)
`LOAD"$",8` shows a real directory and `LOAD"*",8,1` loads a program from a mounted `.d64`, entirely through the emulated drive + serial bus. Next plans: idle-skip performance, fastloader bring-up, then GCR write-back.
