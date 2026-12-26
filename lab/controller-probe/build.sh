#!/bin/bash
# Needs the headers of SDL3 that runtime/scripts/build-sdl.sh installs.
set -euo pipefail
cd "$(dirname "$0")"
x86_64-w64-mingw32-gcc -O2 -Wall probe.c -o probe.exe -static -lxinput1_4 -lwinmm
i686-w64-mingw32-gcc -O2 -Wall probe.c -o probe32.exe -static -lxinput1_4 -lwinmm
clang -arch x86_64 -dynamiclib -O2 -Wall -I../../runtime/deps/include pad.c -o pad.dylib
