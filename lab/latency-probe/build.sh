#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
x86_64-w64-mingw32-gcc -O2 -Wall probe.c -o probe.exe -static -ld3d11 -ld3dcompiler_47 -ldxgi -ldxguid -luuid -lwinmm
