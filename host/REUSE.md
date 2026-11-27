# Reused host services

Audio files and Linux evdev controller files were copied from the local Pet-GPT reference on 2026-11-09. They are source inputs, with no runtime dependency on that checkout. Original copyright and license notices (GNU GPL version 3 or later) are retained. Audio uses XAudio2 on Windows and ALSA on Linux. The ALSA backend still contains a PipeWire path behind `AAE_HAVE_PIPEWIRE`; this build does not define it, so that code is not compiled. The OGG and MP3 decoders are disabled and no decoder headers are included. The emulator's existing CPU and devices are retained.

Local changes to the copied files, to carry back to the source project:

- `input/linux/evdev_device.cpp`: touchpads, touchscreens and tablets are no longer classified as gamepads.
- `input/linux/evdev_joystick.cpp`: a node that cannot be opened is retried for a few rescans before it is given up on, and a reused node that is no longer a gamepad is closed.

`window/monitor_select.cpp` and `.h` are a vendored copy of the master in `C:\Source2026\shared\monitor_select`, identical apart from the first comment line that names the master. Keep them in sync with it. Every Windows GUI target compiles this stable monitor-selection module.

`thirdparty/glew` is GLEW (BSD/MIT licensed), copied from the Pet-GPT tree. It loads the OpenGL 3.3 functions for `frontend/gl_view.cpp`.
