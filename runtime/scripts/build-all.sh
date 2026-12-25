#!/bin/bash
# Complete build of the engine from scratch, in the only order that works:
# `make install` of Wine overwrites the DLLs of DXMT, so DXMT always comes last.
set -euo pipefail
source "$(dirname "$0")/env.sh"
SCRIPTS_DIR="$RUNTIME_DIR/scripts"

# Applies the Bonfire patches to a clone; does nothing for the ones already applied.
apply_patches() {
  local repo="$1" patches="$2" patch
  for patch in "$patches"/*.patch; do
    [ -e "$patch" ] || continue
    if git -C "$repo" apply --reverse --check "$patch" 2>/dev/null; then
      continue
    fi
    git -C "$repo" apply "$patch"
  done
}

mkdir -p "$SRC_DIR"

if [ ! -d "$SRC_DIR/wine" ]; then
  git clone --depth 1 --branch "$WINE_TAG" https://github.com/wine-mirror/wine.git "$SRC_DIR/wine"
fi
apply_patches "$SRC_DIR/wine" "$RUNTIME_DIR/patches/wine"

if [ ! -d "$SRC_DIR/dxmt" ]; then
  git clone https://github.com/3Shain/dxmt.git "$SRC_DIR/dxmt"
  git -C "$SRC_DIR/dxmt" checkout -b bonfire "$DXMT_REF"
  git -C "$SRC_DIR/dxmt" submodule update --init --recursive
fi
apply_patches "$SRC_DIR/dxmt" "$RUNTIME_DIR/patches/dxmt"

"$SCRIPTS_DIR/build-llvm.sh"
"$SCRIPTS_DIR/build-freetype.sh"
"$SCRIPTS_DIR/build-gnutls.sh"
"$SCRIPTS_DIR/build-wine.sh"
"$SCRIPTS_DIR/build-mono.sh"
"$SCRIPTS_DIR/build-dxmt.sh"
