# VIC-II scrolling review — 2026-11-09

## Selected reproducer

Use `C:/Source2026/C64_ROMS/C64 - Demos/C64 - Demos - [PRG]/Raster Blast 2 (1989)(Censor Design).prg` in PAL, with cycle-accurate CPU enabled. The standalone PRG removes disk-loader behavior from this test. The [Zimmers Censor archive](https://www.zimmers.net/anonftp/pub/cbm/c64/demos/pal/Censor%20Design/index.html) lists Rasterblast II in its PAL collection. Local file size is 15,729 bytes, matching that listing; filename year discrepancies do not identify a timing variant.

The installed configuration currently selects NTSC and CycleAccurate=1. It was not changed. A manual diagnostic initialized the real ROMs from `x64/Release`, booted 180 frames, loaded this PRG with autorun, and executed 600 frames separately in PAL and NTSC. Captures at frames 300 and 597–600 are under `test-output/vicii-review/`. The NTSC frame 600 has additional corrupted graphics above the logo that are absent from the PAL frame 600. These are static captures, not proof that all animation is correct; the original reported flicker has not been conclusively reproduced or attributed to a VIC defect.

## Confirmed finding

**P2 — Collision IRQ is raised before a pending collision-register read clears the result.** `VICII.cpp` raises sprite/background and sprite/sprite IRQs within `draw_pixel()` (lines 855/859), then clears the pending collision register in `execute_cycle()` (lines 358–360). VICE 3.10 `src/viciisc/vicii-cycle.c` instead records whether the register was initially empty, draws pixels, performs the pending clear, and only then triggers collision IRQs (lines 407–432).

The manual probe `test-output/vicii-review/collision_probe.cpp` overlaps two sprites and reads `$D01E` on the first collision cycle. The first collision occurs at PAL line 101, cycle 15. Control: collision=$03, IRQ=$F4. With a same-cycle read: collision=$00, IRQ=$F4. Under the referenced VICE ordering the latter must not assert the sprite/sprite IRQ (IRQ=$70 with these inputs). Programs using collision interrupts can therefore receive a spurious interrupt. Both collision IRQ paths share this ordering. This is not yet linked to Raster Blast 2 or the user's scrolling flicker.

The initial review made no production changes and passed the existing 85 checks, which did not cover simultaneous reads and first collisions. The follow-up fix below supersedes that status.

### Collision fix and verification

Implemented on 2026-11-09 at the user's request. `execute_cycle()` now records which collision registers were empty before drawing, performs pending collision-register clears after drawing, and only then latches IRQs for surviving zero-to-nonzero transitions. Pixel drawing only accumulates collision bits. Existing IRQ latches remain set until acknowledged through `$D019`.

Added `test_collision_irq_read_order` to `tests/test_vicii.cpp`, covering both collision types in PAL and NTSC, normal IRQ generation, suppression of the read-cleared source without suppressing the other source, absence of transient IRQ callbacks, preservation of latched IRQs, and rearming after collision data is cleared. The completed regression produced 12 failing assertions before the fix; all 135 VIC checks pass afterwards. The red-run output is `test-output/vicii-review/collision-regression-red.txt`.

Fresh verification: Windows Release CTest 14/14; Linux Release CTest 13/13. Both shared wxWidgets Release GUIs and the retained native Windows Release/x64 project build successfully. Real-ROM GUI boot, startup PRG, resize and fullscreen smoke checks pass on both hosts (`test-output/collision-gui-windows` and `test-output/collision-gui-linux`). Linux GUI testing used Xvfb/Openbox. Windows compilation retained the existing NOMINMAX redefinition warning. The verified shared Windows executable was copied to `x64/Release/C64Emu.exe` and checked against the build output by SHA256. No claim is made that this resolves the separately reported scrolling flicker.

## Remaining investigation

The raster IRQ compare, badline reevaluation, BA delay, and principal sprite DMA/RC update sequences closely follow the local VICE cycle implementation. This is a targeted source comparison, not exhaustive conformance certification. VICE also has a separate display matrix index (`dmli`) in `vicii-draw-cycle.c`, while this renderer takes color/video data from the graphics-fetch latch. Midline vertical-border opening and idle/display transitions need dedicated differential tests before treating that difference as a defect.

Next comparisons should use the same PAL chip model (6569), frame timing and demo section in VICE x64sc. No VICE executable was run in this pass, so the captures are not a pixel-by-pixel comparison against VICE. Residual flicker in PAL needs consecutive-frame/IRQ traces and presentation-cadence checking before assigning a cause.

## Disk work delivery

The previous disk timing pass is complete and installed at `x64/Release/C64Emu.exe`. Windows CTest 14/14 and Linux CTest 13/13 passed, along with both GUI builds, retained native Windows build, real-ROM load/SAVE checks, GUI/worker smoke and Windows Enter/keypad Enter checks. The installed binary and build output were rechecked to have identical SHA256 `563022DC67A4622BA1A2854152C3B347A3BB1280F4D2CC5DA58BB34429A01FAE`. See the disk-bitstream plan and port notes for detailed evidence and remaining limitations.
