## C64Emu 0.4.0

The first packaged release, and a big step in accuracy: **most demos and most cracked disks now run as they do on a real C64**, including border-opening PAL demos and cracks with custom fastloaders and IRQ loaders.

### Highlights

- **Low-level 1541 drive by default.** The drive runs its real DOS ROM on its own 6502 with two VIA chips, clocked at 1 MHz and wired through the IEC bus, so fastloaders, IRQ loaders and copy protections work. Bit-level read path with flux-based clock recovery, D64 (with error info) and G64 images, writes saved back to the image.
- **VIC-II audited against VICE.** Per-cycle schedule, sprite DMA cycle stealing, bad lines every cycle, VICE draw pipeline with sub-cycle register latencies, side and top/bottom border opening, sprites under the border.
- **CIA 6526 on the Lorenz/VICE model.** All 265 programs of the Lorenz C64 test suite 2.15 pass.
- **Real reSID** sound core.
- **New Windows and Linux frontend** (wxWidgets): OpenGL picture, Smooth / Sharp / Crisp / TV screen types, a TV Settings dialog with sixteen live sliders and shareable presets, a reconfigurable keyboard (Symbolic or Positional), game controllers (XInput / evdev), one Open button with drag and drop, a drive LED and track in the status bar.
- **Portable settings:** everything is in `c64Emu.ini`, nothing in the Windows registry.

### Loader and demo fixes in this release

- A CIA2 serial pin set as input pulls its IEC line low, as on hardware (demo loaders that signal through the direction register no longer hang after RUN)
- The IEC bus reaches CIA2 before the drive ticks, fixing timed 2-bit loaders
- Reset reboots the 1541 with the C64, so a fastloader left in drive RAM no longer blocks the next load
- Auto-warp follows IEC traffic, so digitised speech and music right after a load play correctly

### Downloads

| File | For |
| --- | --- |
| `C64Emu-0.4.0-windows-x64-setup.exe` | Windows installer: per user, no administrator rights |
| `C64Emu-0.4.0-windows-x64-portable.zip` | Windows, run from any folder |
| `C64Emu-0.4.0-linux-x86_64.AppImage` | Ubuntu 22.04 and newer, SteamOS |
| `C64Emu-0.4.0-linux-x86_64.flatpak` | Linux with Flatpak |

`SHA256SUMS.txt` lists the checksums.

**ROMs are not included.** Start the program and choose their folder with File > Set ROM Folder. You need `basic.901226-01.bin`, `kernal.901227-02.bin`, `characters.901225-01.bin` and, for the low-level drive, `dos1541`.

### Known issues

- Some cartridges (Ocean, many EasyFlash images) may not load correctly
- Many European demos need PAL: if one hangs on a blank screen, switch to PAL
- No light pen, datasette, or 1571/1581 drives yet

The full list of changes is in `changelog.txt`.
