# Reused host services

Audio files and Linux evdev controller files were copied from the local Pet-GPT reference on 2026-11-09. They are source inputs, with no runtime dependency on that checkout. Original copyright and license notices (GNU GPL version 3 or later) are retained. Audio uses XAudio2 on Windows and ALSA on Linux. The ALSA backend still contains a PipeWire path behind `AAE_HAVE_PIPEWIRE`; this build does not define it, so that code is not compiled. The OGG and MP3 decoders are disabled and no decoder headers are included. The emulator's existing CPU and devices are retained.

Local changes to the copied files, to carry back to the source project:

- `input/linux/evdev_device.cpp`: touchpads, touchscreens and tablets are no longer classified as gamepads.
- `input/linux/evdev_joystick.cpp`: a node that cannot be opened is retried for a few rescans before it is given up on, and a reused node that is no longer a gamepad is closed.
- `input/linux/evdev_joystick.cpp`: triggers (ABS_Z, ABS_RZ) are scaled from their own EVIOCGABS range to 0..255 (`ScaleTrigger`; the raw value used to be compared against the 0..255 threshold), and `evdev_pad_raw()` gives one pad's state without the D-pad override (as in UltraHLE's copy). `input/joystick.h`, `pad_map.*` and the rest of the Allegro-style joy[] code stay, because this file is built on them.

`window/monitor_select.cpp` and `.h` are a vendored copy of the master in `C:\Source2026\shared\monitor_select`, identical apart from the first comment line that names the master. Keep them in sync with it. Every Windows GUI target compiles this stable monitor-selection module.

`thirdparty/glew` is GLEW (BSD/MIT licensed), copied from the Pet-GPT tree. It loads the OpenGL 3.3 functions for `frontend/gl_view.cpp`.

The game controller layer, `input/padin.h`, `input/padin_xinput.cpp`, `input/linux/padin_evdev.cpp` and `input/padin_scale.h`, comes from the author's own UltraHLE project (`src/padin.h`, `pad_win32.c`, `linux/pad_evdev.cpp`), as C++ in a namespace. Left out: the keyboard function (`padin_key`), the WinMM joystick (`padin_joy`) and the Linux controller shortcuts. Fixed on the way: `read` and `rumble` reject a slot outside 0..3; `rumble` does not call XInput for a slot not known to be connected; the device-change flag is atomic (a counter, so every slot sees it whatever order the slots are read in); the Linux stick scaling clamps instead of multiplying into an int16 that wraps at -128 (`padin_scale.h`, tested in `tests/test_pad_to_joystick.cpp`); the Linux lock is released before anything else runs. `input/pad_to_joystick.*` (pad state to C64 joystick bits) is new code.
