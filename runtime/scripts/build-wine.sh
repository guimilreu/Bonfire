#!/bin/bash
# Wine x86_64 (runs under Rosetta) with 32-bit and 64-bit PE.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$BUILD_DIR/wine"
cd "$BUILD_DIR/wine"

# Restricted PKG_CONFIG_LIBDIR: Homebrew in /opt/homebrew is arm64 and must not be linked.
# FFmpeg off: Wine would use it for a second reader of video files that stays off by default; GStreamer reads them.
# Explicit CC: even in an x86_64 shell, Apple's clang produces arm64 by default.
if [ ! -f Makefile ]; then
  arch -x86_64 env \
    CC="clang -arch x86_64" \
    CXX="clang++ -arch x86_64" \
    PKG_CONFIG_LIBDIR="$DEPS_DIR/lib/pkgconfig" \
    CPPFLAGS="-I$DEPS_DIR/include" \
    LDFLAGS="-L$DEPS_DIR/lib" \
    "$SRC_DIR/wine/configure" \
      --prefix="$DIST_DIR" \
      --enable-archs=i386,x86_64 \
      --disable-tests \
      --without-x \
      --without-ffmpeg
fi
arch -x86_64 make -j"$JOBS"
arch -x86_64 make install -j"$JOBS"

# Wine opens these libraries at run time; the engine has to load them from inside itself.
cp -a "$DEPS_DIR"/lib/*.dylib "$DIST_DIR/lib/"

# They refer to each other by the folder where they were built; inside the engine they are neighbours.
for lib in "$DIST_DIR"/lib/*.dylib; do
  [ -L "$lib" ] && continue
  changes=(-id "@loader_path/$(basename "$(otool -D "$lib" | tail -1)")")
  while read -r path; do
    changes+=(-change "$path" "@loader_path/$(basename "$path")")
  done < <(otool -L "$lib" | awk 'NR > 2 && $1 ~ /\/deps\/lib\// { print $1 }')
  install_name_tool "${changes[@]}" "$lib" 2>/dev/null
  codesign --force --sign - "$lib" 2>/dev/null
done

# winegstreamer is linked to GStreamer instead of opening it by name.
install_name_tool -change "$DEPS_DIR/lib/libgstreamer-full-1.0.dylib" "@loader_path/../../libgstreamer-full-1.0.dylib" \
  "$DIST_DIR/lib/wine/x86_64-unix/winegstreamer.so"
