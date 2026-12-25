#!/bin/bash
# wine-mono inside the engine: .NET games and launchers do not open without it.
# The version is the one that the Wine of this engine expects (MONO_VERSION in dlls/appwiz.cpl/addons.c).
set -euo pipefail
source "$(dirname "$0")/env.sh"

ARCHIVE="$BUILD_DIR/wine-mono-$MONO_VERSION-x86.tar.xz"
TARGET="$DIST_DIR/share/wine/mono"

if [ -d "$TARGET/wine-mono-$MONO_VERSION" ]; then
  exit 0
fi
mkdir -p "$BUILD_DIR" "$TARGET"
if [ ! -f "$ARCHIVE" ]; then
  curl -fL --retry 3 -o "$ARCHIVE" "https://dl.winehq.org/wine/wine-mono/$MONO_VERSION/wine-mono-$MONO_VERSION-x86.tar.xz"
fi
tar -xJf "$ARCHIVE" -C "$TARGET"
