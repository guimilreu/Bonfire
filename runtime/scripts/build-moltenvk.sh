#!/bin/bash
# MoltenVK x86_64 (Vulkan on Metal). Wine's configure finds it in deps and turns winevulkan on, so run it before build-wine.sh.
set -euo pipefail
source "$(dirname "$0")/env.sh"

# Fixes made after the last release (1.4.2): crashes with occlusion queries, VK_EXT_depth_clip_enable.
MOLTENVK_REF="5189f8de86ec365860f63bf1da736815cfaea5cd"

mkdir -p "$SRC_DIR" "$BUILD_DIR"
if [ ! -d "$SRC_DIR/moltenvk" ]; then
  git clone https://github.com/KhronosGroup/MoltenVK.git "$SRC_DIR/moltenvk"
  git -C "$SRC_DIR/moltenvk" checkout --quiet "$MOLTENVK_REF"
  # The official library always asks for the newest Metal language, and Metal takes 3 to 4 times longer to compile the
  # shader of a game in version 3.2 or 4.0 than in 3.0 (115 ms against 30): the time that the game stops for each new
  # one. MoltenVK needs nothing newer than 3.0, which is what it uses on macOS 13.
  perl -0pi -e 's/mvkOSVersionIsAtLeast\((26\.0|15\.0, 18\.0, 2\.0|14\.0, 17\.0, 1\.0)\)( \) \{\n\t\t_metalFeatures\.mslVersionEnum)/false$2/g' \
    "$SRC_DIR/moltenvk/MoltenVK/MoltenVK/GPUObjects/MVKDevice.mm"
fi

cmake -B "$BUILD_DIR/moltenvk" -S "$SRC_DIR/moltenvk" \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON \
  -DCPM_SOURCE_CACHE="$SRC_DIR/moltenvk-deps" \
  -DMVK_CONFIG_LOG_LEVEL=error \
  -DMVK_EXCLUDE_SPIRV_TOOLS=ON \
  -G Ninja
cmake --build "$BUILD_DIR/moltenvk" -j "$JOBS"

lib="$DEPS_DIR/lib/libMoltenVK.dylib"
mkdir -p "$DEPS_DIR/lib"
cp -L "$BUILD_DIR/moltenvk/MoltenVK/libMoltenVK.dylib" "$lib"
install_name_tool -id "$lib" "$lib" 2>/dev/null
codesign --force --sign - "$lib"
