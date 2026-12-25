#!/bin/bash
# FreeType x86_64: Wine draws no text without it.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$SRC_DIR" "$BUILD_DIR"
if [ ! -d "$SRC_DIR/freetype" ]; then
  git clone --depth 1 --branch "$FREETYPE_TAG" https://github.com/freetype/freetype.git "$SRC_DIR/freetype"
fi

cmake -B "$BUILD_DIR/freetype" -S "$SRC_DIR/freetype" \
  -DCMAKE_INSTALL_PREFIX="$DEPS_DIR" \
  -DCMAKE_INSTALL_NAME_DIR="$DEPS_DIR/lib" \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON \
  -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON \
  -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON \
  -G Ninja
cmake --build "$BUILD_DIR/freetype"
cmake --install "$BUILD_DIR/freetype"
