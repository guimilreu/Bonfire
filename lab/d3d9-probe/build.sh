#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
for arch in x86_64 i686; do
  suffix=$([ "$arch" = i686 ] && echo 32 || true)
  "$arch-w64-mingw32-gcc" -O2 -Wall probe.c -o "probe$suffix.exe" -static -ld3d9 -ld3dx9_43
  "$arch-w64-mingw32-gcc" -O2 -Wall probe8.c -o "probe8$suffix.exe" -static
done
