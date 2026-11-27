#!/usr/bin/env bash
# Packages dist/linux/c64emu (built by tools/build-linux.sh in org.freedesktop.Sdk//24.08)
# as dist/linux/C64Emu-x86_64.flatpak on the org.freedesktop.Platform 24.08 runtime.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ID=io.github.tcottrill.C64Emu
WORK="${C64EMU_FLATPAK_WORK:-$HOME/c64emu-flatpak}"
OUT="$ROOT/dist/linux"
PKG="$ROOT/packaging/flatpak"
mkdir -p "$WORK" "$OUT"
STAGE="$(mktemp -d "$WORK/stage-XXXXXX")"
flatpak build-init "$STAGE" "$ID" org.freedesktop.Sdk org.freedesktop.Platform 24.08
install -Dm755 "$OUT/c64emu" "$STAGE/files/bin/c64emu"
install -Dm644 "$PKG/$ID.desktop" "$STAGE/files/share/applications/$ID.desktop"
install -Dm644 "$PKG/$ID.metainfo.xml" "$STAGE/files/share/metainfo/$ID.metainfo.xml"
mkdir -p "$STAGE/files/share/icons" && cp -r "$ROOT/packaging/icons/hicolor" "$STAGE/files/share/icons/"
install -Dm644 "$ROOT/LICENSE" "$STAGE/files/share/licenses/c64emu/LICENSE"
install -Dm644 "$ROOT/vendor/wxWidgets/docs/licence.txt" "$STAGE/files/share/licenses/c64emu/wxWidgets.txt"
install -Dm644 "$ROOT/resid16/COPYING" "$STAGE/files/share/licenses/c64emu/reSID.txt"
# Sound goes through the PulseAudio socket (ALSA is routed there by the runtime), game
# controllers need the input devices, and ROMs and disk images are read from the home folder.
flatpak build-finish --command=c64emu --share=ipc --socket=wayland --socket=fallback-x11 --device=dri \
  --socket=pulseaudio --device=all --filesystem=home "$STAGE"
flatpak build-export "$WORK/repo" "$STAGE" preview
flatpak build-bundle --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo "$WORK/repo" "$OUT/C64Emu-x86_64.flatpak.new" "$ID" preview
mv "$OUT/C64Emu-x86_64.flatpak.new" "$OUT/C64Emu-x86_64.flatpak"
(cd "$OUT" && sha256sum C64Emu-x86_64.flatpak > C64Emu-x86_64.flatpak.sha256)
rm -rf "$STAGE"
echo "Flatpak: $OUT/C64Emu-x86_64.flatpak"
