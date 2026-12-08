# Shared Windows/Linux GUI

The CMake `c64emu` target builds the same wxWidgets application on Windows and Linux.

## Build

Requires CMake 3.24+ and C++17. wxWidgets 3.3.4 is a git submodule in `vendor/wxWidgets` and is linked statically (static CRT on Windows, so the exe needs no redistributables). Get it with `git submodule update --init --recursive`, or clone with `--recursive`. Linux additionally requires GTK 3 and ALSA development files. Windows uses the Windows SDK's XAudio2/XInput/WinMM.

The build scripts have the same names as in the other house wxWidgets apps:

| Script | Result |
| --- | --- |
| `build.bat` (`tools/build-windows.ps1`) | Ninja Release build, `dist/c64emu.exe`, then the tests |
| `vs2022.bat` (`tools/make-vs2022.ps1 -Open`) | `build/vs2026/C64Emu.slnx` for Visual Studio 2026, or `build/vs2022/C64Emu.sln` when only 2022 is installed |
| `tools/build-linux.sh` | `dist/linux/c64emu`, then the tests when a display is available |
| `tools/build-all.ps1` | everything below, from Windows (Linux through WSL; `-SkipLinux` for Windows only) |

`tools/build-all.ps1` leaves the four release files and `SHA256SUMS.txt` in `dist/release/`:
the Inno Setup installer, the portable zip, the AppImage and the Flatpak. See
[linux-build.md](linux-build.md) for the Linux packages.

The picture is drawn with OpenGL 3.3 (`frontend/gl_view.cpp`, GLEW in `host/thirdparty/glew`): each frame is a texture on one quad, presented with vsync. Settings > Screen Type chooses Smooth, Sharp, Crisp or TV (a composite-monitor look with blurred luma, more blurred chroma and colour fringing); `--smooth`, `--sharp`, `--crisp` and `--tv` pick one for a single run. If the TV shader cannot be built it is disabled and draws as Smooth. Linux needs the OpenGL and EGL development files (Ubuntu: `libgl1-mesa-dev libegl1-mesa-dev`).

Settings > TV Settings opens a modeless dialog (`frontend/tv_dialog.cpp`) with sixteen sliders for the TV screen type, from a good composite monitor down to a worn-out set with a bad aerial: blur, colour lag, vertical softness, ringing, colour and tint, brightness and contrast, scanlines, ghosting, snow, line wobble, hum bars and corner darkening. Changes apply live while the emulator keeps running, and three presets (Good monitor, Family TV, Worn out) set them all at once. The knob table is in `gl_view.cpp`; each value is saved in c64Emu.ini as `[TV] <name>`. Every window setting (theme, screen type, Pause When Inactive, Capture Mouse on Click, Show Toolbar) is in the ini too; nothing goes to the registry. `--tv-preset N` (0 to 2) or `--tv-preset NAME` (one of your own presets, case-insensitive) picks a preset for one run without saving it, and `--tv-dialog` opens the dialog at start (with `--smoke-test --screenshot` it captures the dialog).

Your own TV presets: Save As... in the dialog stores the current sliders under a name you choose, Delete removes the selected one, and Open Presets Folder shows the files. Each preset is one small UTF-8 text file, `<name>.c64tv`, in the `tv-presets` folder inside the data folder (the folder with `c64Emu.ini`). Lines are `key=value`, `#` starts a comment: a `name=` line, then one line per knob using the save names from `gl_view.cpp` (`luma_blur=0.80`, `saturation=1.00` and so on, always with a `.` decimal point). Loading is forgiving: unknown keys are ignored, a missing knob keeps its default, values are clamped to the knob's range, and a file without `name=` uses its file name. Presets can be copied to another machine, or shared, by copying the `.c64tv` files into that machine's `tv-presets` folder; the dialog re-reads the folder each time it opens. The code is `frontend/tv_presets.cpp`, tested by `tests/test_tv_presets.cpp`.

`-DC64_BUILD_GUI=OFF` builds only the emulator libraries and their tests, without wxWidgets.
The version is written once, in `project(C64Emu VERSION ...)` in `CMakeLists.txt`.

`c64emu --smoke-test [--about] [--screenshot FILE.png]` opens the real window with a synthetic
picture, without ROMs, audio or the user's settings, optionally opens About, optionally saves
what the window draws, and exits. CTest runs it as `smoke_test`.

The app icon comes from `packaging/icons/c64emu.png`; `tools/make-icons.py` (needs Pillow)
writes the Windows `.ico` and the Linux icon sizes from it. Run it again when the artwork changes.

## Source layout

`frontend/`, all in namespace `frontend`:

- `app.cpp`: the `wxApp` (start-up order, exit code, timer resolution)
- `launch_options.*`: the command line and start-up settings as one struct; parsing, data folder, ini
- `key_input.*`: wx key event to the program's key number (Windows virtual-key codes, named)
- `main_frame.h`: the `MainFrame` class; `main_frame.cpp`: construction, shutdown, the 16 ms tick
- `main_frame_menu.cpp`: menu bar, button row, menu and button commands, startup-monitor menu
- `main_frame_paint.cpp`: OpenGL canvas, painting, window size, fullscreen
- `main_frame_input.cpp`: keys, mouse capture, focus and pause logic, drag and drop, Windows messages
- `main_frame_dialogs.cpp`: TV settings, About, Keyboard, joystick keys and Open dialogs
- `main_frame_test.cpp`: the `--smoke` and `--smoke-test` harnesses, apart from production code
- `worker.*`: the emulation thread, its commands and the published snapshot
- `gl_view.*`: the picture as an OpenGL texture and the TV shader; `tv_dialog.*`, `tv_presets.*`: TV settings
- `keyboard_dialog.*`: the Settings > Keyboard dialog; `file_kind.*`: what kind of file Open was given
- `drive_light.*`: the drive light in the status bar
- `about.cpp`, `image.cpp`, `ui.h`: the About box, icons and Ko-fi button shared with the other house apps

## Run and data

```
c64emu --rom-dir /path/to/roms --data-dir /path/to/writable-data
c64emu --rom-dir /path/to/roms "program with spaces.prg"
```

`--rom-dir` names the directory containing `basic.901226-01.bin`, `kernal.901227-02.bin`, `characters.901225-01.bin`, and optionally `dos1541` for low-level drive emulation. Without it, ROMs are sought beside the executable in `roms`. Existing ROMs are not redistributed.

An existing `c64Emu.ini` beside the executable selects portable-install data behavior. Otherwise wx's per-user application directory holds settings, logs and `vdrive`. `--data-dir` overrides this, and `--config` can select a specific INI. Existing INI sections, custom virtual-key numbers and unknown settings are retained. Paths accept spaces and UTF-8. `--cycle` forces cycle-accurate mode; `--silent` disables audio. A positional CRT/BIN, PRG, D64 or G64 is loaded at startup. PRGs wait for BASIC READY before injection.

## Ownership and timing

The GUI owns wx objects and presents immutable copied frame buffers with bilinear scaling, matching the original frontend's GL_LINEAR filtering. Native wx paint operations must run on the GUI thread; this is a deliberate synchronized presentation boundary, not an emulation scheduler. PAL/NTSC palette, NTSC overscan crop, pixel aspect and fullscreen letterboxing follow the original frontend.

One worker owns the C64, drive, mutable settings, input and audio submission. Commands use a mutex-protected queue; status and frames are published snapshots. Repaint/resize never advances the CPU, paused commands remain serviceable, startup precedes interactive readiness, and stop is atomic. Closing requests stop and keeps the frame alive until the worker reports completion and joins. Repeated close follows the same path.

The 6502, VIC, CIA, SID and drive algorithms are retained. Linux substitutes stackful `ucontext` host contexts for Windows fibers to preserve the existing one-cycle drive yielding contract. Windows still uses fibers. Linux evdev and audio host code is reused from the PET reference with its notices retained; Windows keeps XAudio2 and XInput/WinMM.

## Parity and verification

| Feature | Implementation / evidence |
|---|---|
| Cart load/eject, PRG, D64/G64, reset | Shared menus, wx file dialogs, worker path commands; existing cartridge/GCR tests |
| PAL/NTSC, scale 1–4, fullscreen | Shared settings; worker PAL switch; GUI resize/fullscreen smoke |
| HLE/LLE drive | Same core and mode setting; LLE disabled when DOS ROM absent |
| Keyboard and joystick presets/custom keys | Existing symbolic C64 mapping; wx key translation including NumLock-off keypad; settings preserved |
| Mouse capture, F10 release, F11 warp, Alt+Enter | Shared event handlers; release on focus/menu/modal entry |
| About and custom-key dialog | Shared wx dialogs; custom changes apply only on OK |
| Pause and screenshot | Shared additional menu actions; paused repaint and PNG output exercised |
| Startup CLI, UTF-8 paths | Synthetic startup PRG with spaces/Unicode; waits for BASIC READY |
| Settings | CRLF Windows INI regression and existing schema |
| Shutdown | Worker regression and two immediate GUI close requests |
| ROM browser, save states, debugger | Not present in the existing frontend; not invented by this migration |

Run `python tests/gui_smoke.py EXECUTABLE ROM_DIRECTORY OUTPUT_DIRECTORY` for boot and startup-PRG GUI checks in isolated data directories. For isolated Linux testing, install Openbox and use `xvfb-run -a python3 tests/gui_smoke_x11.py ...`. This wrapper runs a test window manager and forces GTK onto the isolated X11 display instead of inheriting WSL's Wayland display. It saves reports, PNG frames and process logs. The startup program changes the border to red, making execution visually distinguishable from normal boot. The GUI smoke also opens and cancels the custom-key dialog.

Verified on 2026-11-09: Windows Release/MSVC and Linux Release/GCC builds; 9/9 core/settings CTest cases on each; real-ROM worker input-release/lifecycle regression on each; both GUI workflows on each. Final artifacts are under `test-output/windows-final` and `test-output/linux-final`. Both boot screenshots show BASIC READY; both startup screenshots show the expected red border. No CPU/device algorithm was replaced.

Hardware gamepad/disconnect/rumble, audible output, native Linux GPU/Wayland behavior and packaging require separate physical-system verification. Xvfb/WSL checks do not establish those properties. No package, commit or publication is produced by this port.

## Game controllers

Controllers go through their own small layer, `host/input/padin.h` (namespace `padin`): up to four pads, each read as one state (buttons in XInput's bit values, sticks -32768..32767 with up positive, triggers 0..255), plus `rumble`, `device_change`, `name` and `shutdown`. `padin_xinput.cpp` reads XInput on Windows; `linux/padin_evdev.cpp` sits on the copied evdev files on Linux (`evdev_pad_raw` in `evdev_joystick.cpp` gives it the raw state). The design is the author's UltraHLE pad layer, with its review faults fixed (see `host/REUSE.md`). `host/input/pad_to_joystick.cpp` turns a pad state into C64 joystick bits (D-pad or left stick steers, A/B/X/Y or a trigger past half fires) and has its own test; `padin_scale.h` is the evdev-to-padin stick scaling, tested too. `C64System::update_joystick(first_port)` gives the first connected pad (lowest slot) the port selected for the keyboard joystick and the second pad the other port; `UpdateJoystick()` in `c64_emu.cpp` resets both ports, applies the pads, then the keyboard keys, so both combine. `frontend/app.cpp` calls `padin::device_change()` on `WM_DEVICECHANGE`; the Linux evdev layer rescans by itself. The old Allegro-style `joystick.cpp` is gone. Real pad input has been tested on neither platform: the mapping and the scaling are unit-tested, the hardware paths only compile and run with no pad connected.

## Windows monitor selection

All Windows GUI builds include the supplied `host/window/monitor_select.cpp` module in every configuration. The project `AGENTS.md` makes this a requirement for future Windows GUI targets too. The supplied implementation is copied unchanged; it has no runtime dependency on its source checkout.

The default is monitor 1, the OS primary. Other monitors are numbered by physical desktop position, not unstable enumeration order. **Settings → Startup Monitor** moves the wx window and saves the chosen monitor's stable device ID and fallback number. A fullscreen window remains fullscreen on the selected monitor. If the monitor is disconnected, selection falls back to the configured number, then primary.

Both frontends read:

```ini
[main]
starting_monitor=1
starting_monitor_id=
```

The wx frontend also accepts `--monitor N` (`-monitor N`) and `--monitor-id ID` (`-monitorid ID`) as session overrides. A numeric override clears the saved ID for that launch. The ID is matched first when provided. Literal `#` separators in saved IDs are preserved by the INI reader. Normal fullscreen entry stays on the window's current monitor.

## Keyboard

What a PC key does on the C64 is decided in one place, `c64_keymap.cpp` (pure logic, unit-tested by `tests/test_keymap.cpp`): `resolve_key(mode, bindings, vk, shift_held)` is used both for live input (`App_KeyCallback` on the emulation thread) and for the key caps of the dialog, so the picture is what typing does. Two layouts:

- **Symbolic** (default): the character your key types is what the C64 gets (Shift+2 is `@`, Shift+' is `"`); C64 SHIFT is added only when that character needs it and the PC Shift keys send nothing.
- **Positional**: every key is the C64 key in the same place on a US keyboard (Tab = CTRL, Esc = RUN/STOP, `[` = @, left Ctrl = C=) and the PC Shift keys are the C64 SHIFT keys.

On top of either layout any key can be overridden: a C64 key, a C64 key with SHIFT held, RESTORE or nothing. F12 is RESTORE until it is rebound. F10, F11, Alt, the Windows/menu keys and the five keys of the current joystick scheme cannot be rebound. **Settings > Keyboard...** opens a modal dialog (the emulator pauses): a picture of a US keyboard of buttons, click a key and choose its action; OK applies, Cancel discards, Restore Defaults clears the overrides. The choice is posted to the worker (`Action::Keyboard`) and saved in the ini:

```ini
[Keyboard]
Mode=symbolic
Bindings=27:64,112:5
```

`Bindings` lists only the changed keys as `virtual-key:action` pairs (action 0 none, 1..64 a C64 key, 101..164 the same with SHIFT, 200 RESTORE); malformed pairs are ignored. `--smoke-test --keyboard-dialog` opens the dialog for a screenshot.

## Window size and the drive light

The window's client width equals the picture's width at every scale (1x to 4x, NTSC and PAL), so the picture never sits between black bars. The button row is a `wxWrapSizer`: when the picture is narrower than the buttons the row wraps onto further lines and the window grows by that height (`MainFrame::bar_height_for`, `size_window`); the Ko-fi button is only the cup logo (`makeKofiButton(parent, true)`, the full-text form is still there). Settings > Show Toolbar (on by default, saved as `[Display] ShowToolbar` by the worker, `--hide-toolbar` hides the row for one run) hides the whole row in a window and the window then shrinks to exactly the picture's height; everything on the row stays in the menus, with "Support me on Ko-fi" in the Help menu. The Ko-fi cup and About share one panel at the end of the row that is widened to fill the line, so they sit at the right edge when everything fits on one line and flow left behind the buttons when it wraps. A window resized by hand keeps the picture's shape and may show bars again. `--smoke` now requires the canvas to be exactly the picture size, also after fullscreen. The status bar's second field holds `DriveLight` (`drive_light.*`): a red LED and the track, like the light on a 1541. With the low-level drive it follows the real LED (VIA2 port B bit 3) and shows the head's track as `T18`; with the high-level drive it lights whenever a serial trap serves a request and shows no track. Both drives keep a sticky "was on since the last look" flag (`take_led_seen`), because the UI samples once per frame and warp runs many emulated frames in between; the light then stays on for at least 3 UI ticks. `--smoke-test --drive-light N` shows it lit at track N for a screenshot.

## Follow-up GUI parity audit

Compared the original Win32 frontend (window code, resources, Raw Input handling and file-dialog paths, since removed) against the shared frontend. The following omissions were found and restored:

| Original behavior | Restoration |
|---|---|
| Application/window icon | Embedded multi-size icon and Windows executable resource |
| Startup centering | Selected monitor work-area centering before first Show |
| Cursor confinement, all mouse buttons, capture title | Windows ClipCursor, left/right/middle/aux clicks, F10 release hint |
| Linear texture filtering | Bilinear wx image scaling |
| Fullscreen-exit dimensions | Reapply current PAL/NTSC/scale; remove extra status-bar height |
| Screensaver/monitor-power and bare-Alt suppression | Windows native-message handling |
| Existing custom-key identities | Right Alt, keypad decimal/delete, lock/Windows keys, F13–F24, bounded native VK fallback |
| About version/icon and Alt+/ or Alt+Shift+/ | Restored version 0.3, application icon and accelerators |
| Successful PRG/disk feedback | Worker notifications; disk directory-load instructions |
| Missing-ROM animated static | Original palette/pattern without CPU advancement |

All original menu actions, keyboard-to-C64 mapping, F12 RESTORE, F11 warp, video crop/aspect formulas, HLE/LLE selection, joystick presets, reset/eject and INI defaults remain represented. The added status bar, pause/screenshot actions, CLI loading and worker-thread architecture are intentional additions. This audit does not claim physical controller, hotplug/DPI or audible-output verification.

Follow-up evidence: Windows CTest 10/10 (including monitor selection and device-ID persistence); Linux CTest 9/9. GUI boot/startup workflows pass on both attached Windows monitors and under Xvfb/Openbox/X11. Checks include selected-monitor placement, right-click confinement/title, native F10 release, custom-key identities, modal cancellation, scale change while fullscreen, exact 576x492 NTSC drawable after fullscreen exit, paused frame invariance and double close. Reports are in `test-output/parity-primary`, `parity-secondary`, and `parity-linux-x11`.

Earlier mixed Xvfb/WSLg-Wayland runs failed the stronger fullscreen geometry assertion. The corrected harness explicitly targets X11; native Wayland fullscreen geometry is not certified by these results.

## Core compatibility fixes (2026-11-09)

After the GUI migration, targeted regressions exposed and now cover:

- CIA TOD reads: return latched tenths before releasing the snapshot, including PAL/NTSC rollover.
- CIA SDR: input-mode writes no longer schedule fake receive interrupts from Timer A. The subsequent serial work below replaces the original output-completion approximation with a clocked pin/shifter model.
- Keyboard: resolve the switch matrix in both directions, with released input pull-ups, CIA DDR/timer outputs, joystick grounding and propagation through closed keys. Test all 64 keys forward/reverse and after release.
- Ultimax VIC mapping: fetch the current cartridge bank's upper 4K of ROMH at VIC $3000-$3FFF in each video bank, and RAM elsewhere (no internal chargen overlay). All normal graphics/sprite fetches use the system memory callback; standalone VIC tests retain their RAM/chargen fallback. Rendered glyph/sprite tests exercise PAL/NTSC, all four video banks, cartridge bank changes and normal mapping restoration.

Hardware references: [MOS 6526 datasheet](https://www.emuverse.ru/downloads/datasheets/peripherals/PIA/6526/mos_6526_cia.pdf), [C64 PLA analysis](https://skoe.de/docs/c64-dissected/pla/c64_pla_dissected_a4ss.pdf), and [VICE VIC fetch mapping](https://github.com/VICE-Team/svn-mirror/blob/main/vice/src/viciisc/vicii-fetch.c). No third-party implementation code was copied for these fixes.

The new CIA and compatibility regressions failed before the changes and pass afterward. Windows Release CTest: 11/11; Linux Release CTest: 10/10. Both shared wx applications and the retained native Windows Release/x64 project build. Real-ROM boot/startup GUI checks and worker lifecycle checks pass on both platforms. Reports are under `test-output/compat-windows`, `compat-linux`, `compat-worker-windows` and `compat-worker-linux`. Linux GUI verification uses Xvfb/Openbox/X11; it does not certify native Wayland or physical hardware. Ultimax coverage uses synthetic rendered patterns, not a claim that every commercial cartridge works.

## Disk surface and CIA serial follow-up (2026-11-09)

G64 mounting now validates track and speed-map bounds before replacing the mounted image, expands packed per-byte speed zones, and honors those zones during reads. Media advancement is independent of the selected drive read divider. Raw writes persist to G64 while preserving unrelated bytes and speed metadata; aliased half-track records stay coherent. The byte writer retains drive-divider pacing, and enabling its write gate clears stale read-SYNC history. The 48-check disk-surface regression uses generated media, including malformed maps, density changes, persistence and aliasing.

CIA serial output now shifts SP on falling CNT edges, clocks bits with Timer A, buffers a following byte, and schedules serial interrupt timing through the existing IRQ pipeline. Serial input samples SP after CNT edges and transfers completed bytes into SDR. Explicit SP/CNT input methods and an open-drain output callback support peripheral wiring. CNT timer modes, reset, stop/restart, direction changes, minimum timer periods and final-bit boundary writes are covered by 362 checks. The stock C64's 1541 IEC bus uses CIA GPIO, not these serial pins; these are separate compatibility improvements.

The serial API uses a defined integer-cycle boundary: external pin changes occur between `execute_cycle()` calls; receive sampling occurs two clocks after a CNT rise. Tests assert cycle traces for that convention and both CIA interrupt variants. This is not hardware certification for arbitrary asynchronous pin phases or every silicon revision. References are the MOS datasheet above and [VICE's CIA timing research](https://github.com/VICE-Team/svn-mirror/blob/main/vice/src/core/ciacore.c); no implementation source was copied.

At this stage the disk reader was still byte-based. The subsequent bitstream work below replaces whole-byte SYNC/noise and adds rotational-phase continuity. Alternate-density writes still do not regenerate physical track lengths or speed maps. No particular protected game was supplied, so generated loading tests do not establish protected-game compatibility.

Final verification: Windows 13/13 and Linux 12/12 CTest cases pass; shared Windows/Linux GUI builds and the retained native Windows Release/x64 build succeed. Real KERNAL/1541 DOS loads of generated D64 and G64 files pass in PAL and NTSC on both platforms, checking all 128 payload bytes. Run `test_disk_load BASE_WITH_ROMS OUTPUT_DIRECTORY` to repeat them. Worker input-release/lifecycle and real-ROM GUI boot/startup/fullscreen smoke tests pass on both platforms. Artifacts are in `test-output/disk-load-final-{windows,linux}`, `disk-cia-worker-{windows,linux}` and `disk-cia-gui-{windows,linux}`. Native Windows compilation reports existing NOMINMAX/conversion warnings.

## Enter-key regression

The wx panel's default dialog keyboard processing consumed Return before the emulation key handler. The emulator canvas now requests `wxWANTS_CHARS`, preserving native key delivery while leaving dialogs and menu accelerators intact.

Run `python tests/gui_keyboard_windows.py EXECUTABLE ROM_DIRECTORY OUTPUT_DIRECTORY` on a Windows desktop. It posts native key messages only to isolated test windows, types `POKE53280,2` through the normal GUI/worker/C64 keyboard path, presses main or keypad Enter, and checks that BASIC executes it by reading the red border. Main Enter failed before the canvas fix; both keys pass afterward. This fills a gap in the earlier smoke checks, which booted/injected programs without typing a BASIC command. Linux's shared GUI build and smoke tests pass, but the native key-message regression is Windows-specific.

## Bit-level disk reader (2026-11-09)

The read path now advances media and read-clock recovery in 16 MHz substeps. Ten consecutive sampled one bits assert SYNC regardless of byte alignment, including across a track wrap. SYNC suppresses byte-ready and resets byte alignment; the first following zero starts the next byte. Density changes affect the sampling clock without changing recorded media speed or replacing otherwise readable data with random whole bytes.

Long regions without recorded transitions produce evolving, reproducible noise transitions after approximately 18–20 microseconds, then at bounded intervals. Clean transitions restore the read amplifier model. This makes weak areas change across revolutions while keeping ordinary GCR stable and leaving disk image bytes untouched. The model approximates analog noise; it is not a measurement of a physical drive's weak-pulse behavior.

Seeks preserve proportional spindle phase across unequal track lengths and per-byte speed maps. Independent review exposed an empty-half-track write that reset spindle phase and a short write-gate pulse that left the byte cursor and phase inconsistent. Both were reproduced with timed SYNC regressions and corrected. Byte-paced writes retain their existing format/alignment limitations: arbitrary bit write splices, variable-density formatting geometry and P64/SCP flux import are not implemented.

Final verification: Windows CTest 14/14; Linux CTest 13/13. The bitstream test makes 44,667 checks, and the surface regression makes 194. Real-ROM PAL/NTSC loads pass for generated D64, ordinary G64 and G64 tracks rotated three bits, on both hosts. SAVE tests use temporary disk copies and verify the directory entry, load address and all 16 payload bytes after motor-off flush. GUI boot/startup/fullscreen and worker lifecycle checks pass on Windows and Linux; native main/keypad Enter tests pass from `x64/Release` with its local ROM directory. Both shared GUI builds and the retained native Windows build succeed. Existing native NOMINMAX/conversion warnings remain.

Artifacts are under `test-output/bitstream-*`; the updated shared Windows binary is `x64/Release/C64Emu.exe`. The keyboard harness now waits for boot progress, labels its windows, captures client painting independently of desktop occlusion, and uses marshalled WM_GETTEXT rather than passing a pointer in a cross-process SB_GETTEXT message. Earlier harness startup/activation/status-query failures are not counted as successful verification; the final labeled release-directory run passed both keys. No commit or game-image modification was made.

## ROM folder and ROM-dependent tests

The ROM folder is taken from `--rom-dir`, then from `[Paths] RomDir` in the ini, then from `roms` beside the executable. File > Set ROM Folder saves the choice and, when the machine could not start for lack of ROMs, boots it at once.

Tests that boot the real machine are registered when CMake is given the ROM folder: `-DC64_TEST_ROM_DIR=/path/to/roms` adds `worker` and `disk_load` and lets `c1541_boot` run. A test whose input file is not available exits with code 77 and is reported as skipped by CTest and `tests/run_tests.bat`.
