#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
x86_64-w64-mingw32-g++ -std=c++20 -O2 -Wall -Wno-unknown-pragmas probe.cpp -o probe.exe -static -ld3d11 -ld3d12 -ld3dcompiler_47 -ldxgi -ldxguid -luuid -lole32
