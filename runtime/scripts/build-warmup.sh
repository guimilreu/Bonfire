#!/bin/bash
# The small Windows program that gets the engine and the effects of a game ready before it opens. See warmup.c.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$DIST_DIR/lib/bonfire"
x86_64-w64-mingw32-gcc -O2 -Wall -s -static -mwindows "$RUNTIME_DIR/warmup/warmup.c" -o "$DIST_DIR/lib/bonfire/warmup.exe" -ld3d11 -ld3d9
