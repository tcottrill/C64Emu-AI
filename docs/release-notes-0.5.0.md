## C64Emu 0.5.0

This release adds the **datasette**: tape games now load from `.tap` images through the real KERNAL tape routines.

### New

- **Datasette with TAP tape images.** File > Load Tape (or Open, or drop the file on the window) attaches a `.tap` image: TAP v0 and v1, PAL or NTSC, scaled to the machine clock. Type `LOAD`, press Enter, then choose Tape > Play; the order does not matter. Type `RUN` at READY.
- **Tape menu** with the datasette's keys: Play, Stop, Rewind and Eject. The status bar shows the tape's state.
- **Fast-forward while the tape motor runs**, so a tape loads in seconds instead of minutes. Set `[Tape] WarpWhilePlaying=0` in `c64Emu.ini` to load at real speed.

### Changed

- The bundled GLEW is replaced by a small generated OpenGL loader; the program is otherwise unchanged
- `vs2022.bat` generates the Visual Studio solution for the newest Visual Studio installed

### Downloads

| File | For |
| --- | --- |
| `C64Emu-0.5.0-windows-x64-setup.exe` | Windows installer: per user, no administrator rights |
| `C64Emu-0.5.0-windows-x64-portable.zip` | Windows, run from any folder |
| `C64Emu-0.5.0-linux-x86_64.AppImage` | Ubuntu 22.04 and newer, SteamOS |
| `C64Emu-0.5.0-linux-x86_64.flatpak` | Linux with Flatpak |

`SHA256SUMS.txt` lists the checksums.

**ROMs are not included.** Start the program and choose their folder with File > Set ROM Folder. You need `basic.901226-01.bin`, `kernal.901227-02.bin`, `characters.901225-01.bin` and, for the low-level drive, `dos1541`.

### Known issues

- Many European demos need PAL: if one hangs on a blank screen, switch to PAL
- No light pen or 1571/1581 drives yet

The full list of changes is in `changelog.txt`.
