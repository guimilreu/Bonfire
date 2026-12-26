#!/bin/bash
# Puts in the engine the license of everything inside it. Run it after the sources are there; build-all.sh does.
# Usage: collect-licenses.sh [ENGINE_FOLDER]
set -euo pipefail
source "$(dirname "$0")/env.sh"

OUT="${1:-$DIST_DIR}/licenses"
MISSING=0
rm -rf "${OUT:?}"
mkdir -p "$OUT"

# add NAME FILE...: a file that moved in a new version stops the build instead of leaving the engine without it.
add() {
  local name="$1" file
  shift
  mkdir -p "$OUT/$name"
  for file in "$@"; do
    if [ -f "$file" ]; then
      cp "$file" "$OUT/$name/"
    else
      echo "license not found: $file" >&2
      MISSING=1
    fi
  done
}

add Wine "$SRC_DIR"/wine/{LICENSE,LICENSE.OLD,COPYING.LIB,AUTHORS}
for library in "$SRC_DIR"/wine/libs/*/; do
  name="$(basename "$library")"
  for file in "$library"/{LICENSE*,COPYING*,COPYRIGHT*}; do
    [ -f "$file" ] && add "Wine/$name" "$file"
  done
done
add DXMT "$SRC_DIR"/dxmt/{LICENSE,LICENSE.OLD,COPYING.LIB}
add DXMT/nvapi "$SRC_DIR/dxmt/external/nvapi/License.txt"
add LLVM "$TOOLCHAINS_DIR/llvm-project/llvm/LICENSE.TXT"
add DXVK-Sarek "$SRC_DIR/dxvk/LICENSE"
add MoltenVK "$SRC_DIR/moltenvk/LICENSE"
add SPIRV-Cross "$SRC_DIR"/moltenvk-deps/spirv-cross/*/SPIRV-Cross/LICENSE
add cereal "$SRC_DIR"/moltenvk-deps/cereal/*/cereal/LICENSE
add Vulkan-Headers "$SRC_DIR"/moltenvk-deps/vulkan-headers/*/Vulkan-Headers/LICENSE.md
add FFmpeg "$SRC_DIR"/ffmpeg/{LICENSE.md,COPYING.LGPLv2.1}
GSTREAMER="$SRC_DIR/gstreamer/subprojects"
for part in gstreamer gst-plugins-base gst-plugins-good gst-plugins-bad gst-plugins-ugly gst-libav orc proxy-libintl-*; do
  # Unquoted, so that the version in the name of the folder can change.
  add "GStreamer/${part%-\*}" "$GSTREAMER"/$part/COPYING
done
add GLib "$GSTREAMER"/glib-*/COPYING
add libffi "$GSTREAMER"/libffi-*/LICENSE
add PCRE2 "$GSTREAMER"/pcre2-*/LICENCE.md
add libogg "$GSTREAMER"/libogg-*/COPYING
add libvorbis "$GSTREAMER"/libvorbis-*/COPYING
add GnuTLS "$SRC_DIR"/gnutls/{AUTHORS,COPYING.LESSERv2}
add Nettle "$SRC_DIR"/nettle/{AUTHORS,COPYING.LESSERv3,COPYINGv2,COPYINGv3}
add GMP "$SRC_DIR"/gmp/{AUTHORS,COPYING.LESSERv3,COPYINGv2,COPYINGv3}
add FreeType "$SRC_DIR/freetype/LICENSE.TXT" "$SRC_DIR/freetype/docs/FTL.TXT"
add SDL3 "$SRC_DIR/sdl3/LICENSE.txt"
add sdl2-compat "$SRC_DIR/sdl2-compat/LICENSE.txt"

cat > "$OUT/README.txt" <<TXT
Bonfire is Apache-2.0. The engine inside it is made of the projects in this folder, each under its own license.

Wine, DXMT, FFmpeg, GStreamer, GLib, GnuTLS, Nettle, and GMP are under the GNU LGPL. Their sources, with the changes that
Bonfire makes, are in the file Bonfire-engine-source.tar.xz of each release:
https://github.com/guimilreu/Bonfire/releases

The engine also has Wine Mono $MONO_VERSION, unchanged. Its licenses and its sources are here:
https://dl.winehq.org/wine/wine-mono/$MONO_VERSION/

You can replace any of these parts: the engine is the folder Contents/Resources/engine of the app, and the scripts that
build it are in https://github.com/guimilreu/Bonfire/tree/main/runtime
TXT
[ "$MISSING" = 0 ]
