# Reused host services

Audio files and Linux evdev controller files were copied from the local Pet-GPT reference on 2026-11-09. They are source inputs, with no runtime dependency on that checkout. Original copyright and license notices are retained. Audio uses XAudio2 on Windows and ALSA on Linux; optional PipeWire support remains in the reused backend. Decoder headers retain their upstream notices. The emulator's existing CPU and devices are retained.

`window/monitor_select.cpp` and `.h` were copied unchanged from the user's supplied `AAE_publish_new_vector_test/aae/system/window` files on 2026-11-09. Every Windows GUI target compiles this stable monitor-selection module.
