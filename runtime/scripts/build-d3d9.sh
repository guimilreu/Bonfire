#!/bin/bash
# DXVK (Direct3D 8 and 9 on Vulkan), installed as builtin DLLs in a folder of their own, beside the ones of Wine:
# patches/wine/0020 chooses between the two. It is the Sarek branch because the main one needs geometry shaders
# and null descriptors, which MoltenVK does not have.
# Needs build-wine.sh and build-moltenvk.sh to have finished, and glslangValidator.
set -euo pipefail
source "$(dirname "$0")/env.sh"

DXVK_REF="7c76eed915ee4b9f88039adf3afd7723a5c6eea8" # v1.15.0

if [ ! -d "$SRC_DIR/dxvk" ]; then
  git clone https://github.com/pythonlover02/dxvk-sarek.git "$SRC_DIR/dxvk"
  git -C "$SRC_DIR/dxvk" checkout --quiet "$DXVK_REF"
  git -C "$SRC_DIR/dxvk" submodule update --init include/spirv include/vulkan
  git -C "$SRC_DIR/dxvk" apply "$RUNTIME_DIR"/patches/dxvk/*.patch
fi

for target in "64 x86_64" "32 i686 i386"; do
  read -r bits compiler folder <<< "$target"
  build="$BUILD_DIR/dxvk$bits"
  install_dir="$DIST_DIR/lib/wine/dxvk/${folder:-$compiler}-windows"

  if [ ! -d "$build" ]; then
    meson setup "$build" "$SRC_DIR/dxvk" \
      --cross-file "$SRC_DIR/dxvk/build-win$bits.txt" \
      --buildtype release \
      -Denable_dxgi=false \
      -Denable_d3d10=false \
      -Denable_d3d11=false \
      -Denable_ddraw=false
  fi
  meson compile -C "$build" -j "$JOBS"

  mkdir -p "$install_dir"
  cp "$build/src/d3d8/d3d8.dll" "$build/src/d3d9/d3d9.dll" "$install_dir"
  "$compiler-w64-mingw32-strip" "$install_dir"/*.dll
  # With prefer-native, a mod or wrapper that a game brings as d3d9.dll is used before this one.
  "$BUILD_DIR/wine/tools/winebuild/winebuild" --builtin --prefer-native "$install_dir"/*.dll
done
