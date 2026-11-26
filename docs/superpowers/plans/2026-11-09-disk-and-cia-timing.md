# Disk and CIA timing implementation plan

**Goal:** Improve protected-disk loading first, then replace the CIA serial completion approximation with a clocked pin/shifter model.

**Architecture:** Preserve the existing CPU/VIA/CIA cores and host backends. Separate media advancement from the drive read divider, honor G64 speed maps, and keep disk data intact on rejected mounts. CIA serial work uses explicit pins, buffering and scheduled edges in the existing per-cycle clock and interrupt pipeline.

**Scope:** User requested disk fixes first, then CIA serial (2026-11-09). Do not equate CIA SP/CNT with the stock 1541 IEC interface. Do not claim universal protection compatibility or physical-chip certification.

- [x] Add failing synthetic G64 tests for variable speed, independent media rotation, malformed maps and half-track data.
- [x] Correct G64 parsing and separate media/read clocks; retain D64 error information and existing write semantics. Document remaining byte-level/flux limitations.
- [x] Add failing CIA serial tests for TX pin timing, buffered bytes, RX pin sampling, interrupts, reset/mode changes and CNT timer modes.
- [x] Implement the CIA pin/shifter state machine and validate exact cycle traces under the documented clock convention.
- [x] Build/test Windows and Linux; run GUI and worker smoke tests and retained Windows build.
- [x] Review the complete change, record test evidence and remaining protection work.
- [x] Prioritize reported Enter regression: reproduce with native Windows messages, fix canvas dialog navigation, verify main/keypad Enter executes a typed BASIC command.

## Verification constraints

Tests use generated data and existing local ROMs, never alter game images. Preserve all existing GUI/monitor behavior and unrelated local changes. No new CPU core. Changes remain uncommitted unless requested.

## Evidence / rulings

- Baseline disk audit: G64 variable-speed entries are discarded; density selects both read cadence and media advancement; sync recognizes two whole FF bytes only. G64 changes remain in memory but are not persisted. These are separate from CIA serial accuracy.
- CIA reference: MOS 6526 datasheet and VICE timing research. Sub-cycle asynchronous SP/CNT behavior needs an explicit phase convention and hardware trace validation; do not hide it behind a cycle-exact label.
- Final: Windows 13/13 and Linux 12/12 CTest suites; 48 disk-surface checks and 362 serial checks. Generated D64/G64 KERNAL loads pass for PAL/NTSC on both hosts. GUI and worker smoke checks pass, as does the retained Windows build. Detailed evidence/limits are in `docs/wxwidgets-port.md`.
- Independent review caught write-position, alias-cache and stale-SYNC issues; regressions and fixes are included. Follow-up review found no additional blockers. Full bit-cell/flux modeling and asynchronous hardware CIA trace certification remain outside this verified implementation.
