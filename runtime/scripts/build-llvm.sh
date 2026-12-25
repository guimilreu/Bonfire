#!/bin/bash
# LLVM 15 x86_64 (static libraries only): DXMT uses it to generate Metal IR from DXBC.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$TOOLCHAINS_DIR"
if [ ! -d "$TOOLCHAINS_DIR/llvm-project" ]; then
  git clone --depth 1 --branch "$LLVM_TAG" https://github.com/llvm/llvm-project.git "$TOOLCHAINS_DIR/llvm-project"
fi

cmake -B "$TOOLCHAINS_DIR/llvm-build" -S "$TOOLCHAINS_DIR/llvm-project/llvm" \
  -DCMAKE_INSTALL_PREFIX="$TOOLCHAINS_DIR/llvm" \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 \
  -DLLVM_HOST_TRIPLE=x86_64-apple-darwin \
  -DLLVM_ENABLE_ASSERTIONS=Off \
  -DLLVM_ENABLE_ZSTD=Off \
  -DCMAKE_BUILD_TYPE=Release \
  -DLLVM_TARGETS_TO_BUILD="" \
  -DLLVM_BUILD_TOOLS=Off \
  -DLLVM_VERSION_PRINTER_SHOW_HOST_TARGET_INFO=Off \
  -G Ninja
cmake --build "$TOOLCHAINS_DIR/llvm-build"
cmake --install "$TOOLCHAINS_DIR/llvm-build"
