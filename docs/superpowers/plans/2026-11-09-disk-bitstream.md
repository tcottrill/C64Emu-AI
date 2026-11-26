# Disk bitstream implementation plan

**Goal:** Improve protected D64/G64 loading with bit-level SYNC, read-clock recovery and weak-bit behavior, preserving ordinary loads and existing writes.

**Architecture:** Extend the existing GCRDisk surface, without replacing CPU/VIA code. Track media position independently of read electronics at 16 MHz resolution (16 reference clocks per drive cycle). G64 bits represent transitions; each recorded bit cell is 4*(16-zone) reference clocks. A transition recenters the sampling clock; ten consecutive sampled ones assert SYNC and hold the byte counter reset. The first zero after SYNC starts a new byte. G64 has no analog pulse-strength metadata: weak bits are modeled as reproducible, evolving noise transitions after roughly 18–20 microseconds without recorded transitions, not as modifications to image data.

**Scope authorization:** Continuation of the user's requested disk timing improvements, specifically bit-level sync and weak bits. Implement in the existing shared workspace to retain the uncommitted port/core work; no commit, new dependency or format import is requested. Implementation choices below are engineering assumptions, not hardware certification.

## Task 1: Read electronics and SYNC

Files: `gcr_disk.h`, `gcr_disk.cpp`, `tests/test_disk_bits.cpp`, `tests/test_disk_surface.cpp`, `CMakeLists.txt`, `tests/run_tests.bat`.

- [ ] Add failing generated G64 tests for nine versus ten ones, every bit alignment and density, track-wrap SYNC, and first-byte alignment after SYNC. Check SYNC every drive cycle and no byte-ready during SYNC.
- [ ] Implement a 10-bit read shift register and independent media/sample phases; latch a byte only after eight nonsync bits. Remove whole-byte wrong-density noise. Preserve existing drive CA1/SO integration.
- [ ] Update old surface fixtures to use stable GCR-like data (long raw zero runs now intentionally read weak); verify density switching reacquires alignment at SYNC without changing media position.
- [ ] Keep current byte write semantics explicitly bounded; clear read state on write gate/mount/eject. Verify existing write, D64 error and alias cases.

## Task 2: Weak bits and head phase

- [ ] Add failing long-zero/unformatted tests: repeated revolutions differ; two fresh readers reproduce the same sequence; stable data stays stable; SYNC following weak regions recovers known bytes; reads never dirty or change image files.
- [ ] Add seed-driven noise transitions only after the no-transition timeout, with bounded stochastic spacing. Keep the generator running across revolutions and seeks; reset on new mount. Do not use wall-clock randomness.
- [ ] Preserve proportional rotational phase across half-track/track changes, including unequal track lengths, per-byte speeds and unformatted areas. Add a timed seek regression.

## Task 3: Integration and delivery

- [ ] Run focused tests, full Windows/Linux suites, real KERNAL/1541 DOS D64/G64 PAL/NTSC loads, and GUI/worker smoke checks. Build both shared GUIs and the retained native Windows project.
- [ ] Add a real-ROM G64 load with all tracks bit-rotated to prove byte-unaligned reads work through DOS.
- [ ] Obtain independent review; fix important findings with regressions. Document evidence, analog/flux/write limitations, then update the Windows executable without interrupting a running user instance.

## Review focus

Density changes must not rotate the disk faster/slower or fabricate random bytes. SYNC may straddle both byte and track boundaries. Weak data must vary across revolutions but never corrupt backing storage. Seek/mount/write transitions must not leak old SYNC or a partially assembled byte. Byte-latched writes must keep their preexisting pacing and persistent output.

## References and limits

Hardware clock/block diagrams and [VICE rotation timing research](https://github.com/VICE-Team/svn-mirror/blob/main/vice/src/drive/rotation.c) guide behavior; write original implementation code. [G64 format](https://vice-emu.sourceforge.io/vice_17.html) supplies per-byte speed zones, not measured analog flux strength. No promise of all protected games, exact analog noise, arbitrary write-splice geometry, P64/SCP import or physical-drive certification.

## Evidence

## Completed after resume — 2026-11-09

All implementation and integration tasks above are complete. Independent review found an unformatted-track write-phase reset; its related partial-write-gate phase inconsistency was also corrected. The added regression checks failed before those fixes (52 failures) and passed afterwards. Final bitstream suite: 44,667 checks; disk-surface suite: 194 checks.

Final Windows CTest: 14/14; Linux CTest: 13/13. Both shared Release GUIs and the retained native Windows Release/x64 project build. Both hosts pass real-ROM PAL/NTSC D64, G64 and three-bit-rotated G64 loads, SAVE with directory and payload verification, and GUI/worker smoke checks. Windows main Enter and keypad Enter pass from the release directory with its ROM files. Earlier keyboard-harness activation/capture failures were corrected and the final labeled run passed; see `docs/wxwidgets-port.md` for evidence and limitations.

Delivered the verified shared Windows executable to `x64/Release/C64Emu.exe`; its SHA256 matches the build output: `563022DC67A4622BA1A2854152C3B347A3BB1280F4D2CC5DA58BB34429A01FAE`. Changes remain uncommitted. Weak noise remains approximate; byte-level write-splice/format geometry and missing P64/SCP imports remain limitations.

The paused checkpoint below is historical and is superseded by this completion record.

## Paused checkpoint — 2026-11-09

Paused at the user's request. No commit or executable delivery for this pass. The installed `x64/Release/C64Emu.exe` remains the previous verified Enter/disk/CIA build; do not describe the new bitstream work as delivered.

Implemented in the current shared workspace:

- `gcr_disk.cpp/.h`: independent recorded-bit and sampling clocks at 16 MHz resolution; midpoint transitions, sampling-clock recentering, ten-bit SYNC and post-SYNC byte alignment. No random whole-byte replacement on a density mismatch.
- Weak-region noise transitions after 18–20 microseconds without a recorded transition, then bounded 2–25 microsecond spacing. Per-instance xorshift generator evolves across revolutions/seeks and resets on mounting an image. Reads never modify the backing data.
- Proportional rotation mapping on seeks using per-byte clock prefix sums, including variable-speed tracks. Mount/eject/seek clear partial read/SYNC state. Existing byte-paced writer retained with its documented alignment/geometry limitations.
- New `tests/test_disk_bits.cpp`, wired into CMake and the Windows batch runner; old surface fixtures now use stable GCR-like bytes so deliberate long zero runs are tested only as weak data. Existing GCR smoke checks SYNC independently of byte-ready because SYNC now suppresses byte-ready.
- `tests/test_disk_load.cpp` now generates a second G64 with every track rotated three bits, exercising byte-unaligned reads through the real C64 KERNAL/1541 DOS.

Observed evidence:

- New bitstream tests failed on the old reader: 2,116 failures, including unaligned SYNC and invariant zero regions. Initial implementation passed 43,351 checks.
- Unequal-length, variable-speed half-track seek test failed on the old position-preserving behavior, then passed after proportional phase mapping. Its prefix fixture was corrected to end in zero so it did not unintentionally extend the SYNC run by a bit.
- Latest focused Windows results: `test_disk_bits` 43,712/43,712; `test_disk_surface` 194/194; `test_d64err` 29/29; `test_gcr` 1,297/1,297 with `D64_PATH=test-output/bitstream-load-first/generated.d64`.
- Before the seek-phase change, Windows real-ROM loading passed for ordinary D64/G64 and three-bit-rotated G64, each in PAL and NTSC. These **must be rerun after the phase changes**. Logs/fixtures are in `test-output/bitstream-load-first`, `bitstream-load-unaligned`, and `disk-bits-*.txt`.
- No independent review yet. No Linux rebuild for this pass yet. No background build/test process is intentionally left running.

Resume next:

1. Inspect current diff without resetting the pre-existing uncommitted port/CIA/core work. Review weak/density edge cases, virtual unformatted-track phase and write-gate transitions; add meaningful missing regressions as needed.
2. Build all Windows targets and Linux targets, run complete CTest suites and updated PAL/NTSC D64/G64/unaligned load integration. Exercise existing SAVE-on-copy regression too, since read/seek changes can affect write positioning.
3. Run GUI/worker smoke checks on both hosts and native Windows Enter regression; build retained Windows project.
4. Obtain one independent review (authorized by executing-plans workflow); address important findings with failing regressions before fixes.
5. Update `docs/wxwidgets-port.md` (it currently describes the previous byte-level limitations), record final evidence and remaining analog/flux/write-splice limits. Copy the verified Windows binary to `x64/Release/C64Emu.exe` only after checks, requesting closure if the user's instance locks it. Leave changes uncommitted unless asked.

Useful commands (PowerShell cwd `C:/Source2026/C64Emu`):

```
cmake --build build/windows --config Release -- /m:1 /nr:false
ctest --test-dir build/windows -C Release --output-on-failure
build/windows/Release/test_disk_load.exe C:/Source2026/C64Emu/x64/Release C:/Source2026/C64Emu/test-output/bitstream-load-final-windows
wsl -d Ubuntu -- cmake --build /mnt/c/Source2026/C64Emu/build/linux -j4
wsl -d Ubuntu -- ctest --test-dir /mnt/c/Source2026/C64Emu/build/linux --output-on-failure
wsl -d Ubuntu -- /mnt/c/Source2026/C64Emu/build/linux/test_disk_load /mnt/c/Source2026/C64Emu/x64/Release /mnt/c/Source2026/C64Emu/test-output/bitstream-load-final-linux
```

WSL and GUI launch commands require escalation on this host. Windows full builds are reliable escalated with `/m:1 /nr:false`. Existing smoke commands and retained build invocation are recorded in the preceding disk/CIA work and port documentation. `tests/diag_save.cpp` copies its input image to `tests/_save_test.d64`; never direct it at a user's original for writing.
