#!/bin/bash
# DXMT (D3D12/D3D11/D3D10 on Metal), installed as a builtin DLL inside the engine.
# Needs build-llvm.sh and build-wine.sh to have finished.
set -euo pipefail
source "$(dirname "$0")/env.sh"

NATIVE_FILE="$RUNTIME_DIR/scripts/meson-native-x86_64.ini"

cd "$SRC_DIR/dxmt"

if [ ! -d "$BUILD_DIR/dxmt64" ]; then
  meson setup "$BUILD_DIR/dxmt64" \
    --cross-file build-win64.txt \
    --native-file "$NATIVE_FILE" \
    --prefix "$DIST_DIR/lib/wine" \
    --buildtype release \
    -Dnative_llvm_path="$TOOLCHAINS_DIR/llvm" \
    -Denable_d3d12=true \
    -Denable_nvapi=true \
    -Denable_nvngx=true \
    -Dwine_build_path="$BUILD_DIR/wine"
fi
meson compile -C "$BUILD_DIR/dxmt64" -j "$JOBS"
meson install -C "$BUILD_DIR/dxmt64"

# The 32-bit build only produces PE DLLs; it uses the 64-bit unixlib above.
if [ ! -d "$BUILD_DIR/dxmt32" ]; then
  meson setup "$BUILD_DIR/dxmt32" \
    --cross-file build-win32.txt \
    --native-file "$NATIVE_FILE" \
    --prefix "$DIST_DIR/lib/wine" \
    --buildtype release \
    -Denable_d3d12=true \
    -Dwine_build_path="$BUILD_DIR/wine"
fi
meson compile -C "$BUILD_DIR/dxmt32" -j "$JOBS"
meson install -C "$BUILD_DIR/dxmt32"
