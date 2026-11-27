# Linux build

C64Emu uses the same wxWidgets code on Linux as on Windows (wxGTK 3, wx 3.3.4
statically linked). Sound goes through ALSA, game controllers through evdev. The
Flatpak runs on the freedesktop 24.08 runtime.

## Install on Ubuntu or SteamOS

Two packages (see "Releases" in the README for the release file names):

- **AppImage** (`C64Emu-x86_64.AppImage`): no installation. Make it executable and run it:
  `chmod +x C64Emu-*.AppImage && ./C64Emu-*.AppImage`. Runs on Ubuntu 22.04 and newer and
  SteamOS; it uses the desktop's own GTK and ALSA, so it follows the desktop theme and runs
  natively on Wayland. Uses `libfuse2` to mount itself; without it run it with
  `--appimage-extract-and-run`.
- **Flatpak** (`C64Emu-x86_64.flatpak`), below.

Copy `dist/linux/C64Emu-x86_64.flatpak` to your Linux machine. In SteamOS use
Desktop Mode. Open the file in the software installer, or run:

```sh
flatpak install --user ./C64Emu-x86_64.flatpak
flatpak run io.github.tcottrill.C64Emu//preview
```

The first installation may download the freedesktop 24.08 runtime from Flathub.
This is a local test build, not a Flathub release. Installing a newer bundle the
same way replaces it.

## ROM files and settings

The C64 ROM files are not part of either package. Start C64Emu and choose the
folder that holds them with File > Set ROM Folder; the choice is saved. The
Flatpak can read your home folder, so keep the ROMs and disk images there.

Settings and the log are kept in `~/.local/share/C64Emu` (the Flatpak keeps its
own copy under `~/.var/app/io.github.tcottrill.C64Emu`).

Game controllers: the first connected gamepad is joystick port 2. On a normal
installation your user must be able to read `/dev/input/event*` (on most
desktops the logged-in user can; otherwise add it to the `input` group). The
Flatpak is given the input devices.

## Build from source

On a system with GTK 3 and ALSA development files, CMake 3.24+ and Ninja:

```sh
git submodule update --init --recursive
sh tools/build-linux.sh        # dist/linux/c64emu, then the tests if a display is available
```

On Ubuntu the packages are `g++ cmake ninja-build pkg-config libgtk-3-dev libasound2-dev
libpng-dev zlib1g-dev libgl1-mesa-dev libegl1-mesa-dev`.

## Build the packages

Both package builds are run from Windows by `tools/build-all.ps1` through WSL, or
directly on Linux:

- `tools/build-linux-appimage.sh` builds the AppImage inside an Ubuntu 22.04 userland
  started with bubblewrap, so it runs on 22.04 and newer whatever this machine runs. It
  needs bash, curl, tar and bwrap, no root. Every download is pinned by version and
  SHA-256 and cached in `~/c64emu-appimage`. The finished AppImage is smoke-tested
  under Xvfb before it is copied to `dist/linux/`.
- The Flatpak is built in two steps: the program inside `org.freedesktop.Sdk//24.08`
  with `tools/build-linux.sh`, then `tools/package-flatpak.sh`, which writes
  `dist/linux/C64Emu-x86_64.flatpak`. Install the SDK once with
  `flatpak install --user flathub org.freedesktop.Sdk//24.08 org.freedesktop.Platform//24.08`.

The Flatpak permissions are: Wayland with X11 fallback, GPU, PulseAudio for sound,
all devices (for game controllers), and the home folder (ROMs and disk images).

## App ID

The app ID is `io.github.tcottrill.C64Emu`: the desktop file, the metainfo, the icon
names and the Wayland app_id all use it. A Flathub submission needs the ID to match the
GitHub repository name, so settle the repository name before submitting.
