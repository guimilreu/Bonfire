#!/bin/bash
# SDL x86_64: winebus reads controllers through it and shows each one to games as an XInput gamepad,
# with rumble. Without it, macOS hands over raw HID reports that XInput games do not understand.
# Wine 11 uses the API of SDL2, so sdl2-compat translates it to SDL3, the version that still gets
# new controllers and fixes for new versions of macOS.
set -euo pipefail
source "$(dirname "$0")/env.sh"

SDL_TAG="release-3.4.22"
SDL2_COMPAT_TAG="release-2.32.76"

mkdir -p "$SRC_DIR" "$BUILD_DIR"
if [ ! -d "$SRC_DIR/sdl3" ]; then
  git clone --depth 1 --branch "$SDL_TAG" https://github.com/libsdl-org/SDL.git "$SRC_DIR/sdl3"
fi
if [ ! -d "$SRC_DIR/sdl2-compat" ]; then
  git clone --depth 1 --branch "$SDL2_COMPAT_TAG" https://github.com/libsdl-org/sdl2-compat.git "$SRC_DIR/sdl2-compat"
fi

build() {
  local name="$1"
  shift
  cmake -B "$BUILD_DIR/$name" -S "$SRC_DIR/$name" \
    -DCMAKE_INSTALL_PREFIX="$DEPS_DIR" \
    -DCMAKE_INSTALL_NAME_DIR="$DEPS_DIR/lib" \
    -DCMAKE_PREFIX_PATH="$DEPS_DIR" \
    -DCMAKE_OSX_ARCHITECTURES=x86_64 \
    -DCMAKE_BUILD_TYPE=Release \
    -G Ninja \
    "$@"
  cmake --build "$BUILD_DIR/$name" -j "$JOBS"
  cmake --install "$BUILD_DIR/$name"
}

# Only controllers: the window, sound and drawing of the game belong to Wine.
build sdl3 \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
  -DSDL_VIDEO=OFF -DSDL_AUDIO=OFF -DSDL_RENDER=OFF -DSDL_GPU=OFF -DSDL_CAMERA=OFF -DSDL_DIALOG=OFF -DSDL_TRAY=OFF
build sdl2-compat \
  -DSDL2COMPAT_TESTS=OFF -DSDL2COMPAT_X11=OFF
# The name that Wine's configure asks pkg-config for.
ln -sf sdl2-compat.pc "$DEPS_DIR/lib/pkgconfig/sdl2.pc"
