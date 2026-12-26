#!/bin/bash
# Needs glslangValidator and the Vulkan headers that build-moltenvk.sh downloads.
set -euo pipefail
cd "$(dirname "$0")"
HEADERS="${VULKAN_HEADERS:-$(echo ../../runtime/src/moltenvk-deps/vulkan-headers/*/Vulkan-Headers/include)}"
for stage in vert frag; do
  glslangValidator --quiet -V "triangle.$stage" --vn "triangle_$stage" -o "triangle.$stage.h"
done
x86_64-w64-mingw32-gcc -O2 -Wall -I"$HEADERS" probe.c -o probe.exe -static
i686-w64-mingw32-gcc -O2 -Wall -I"$HEADERS" probe.c -o probe32.exe -static
