#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
LIBS="-lmfplat -lmfreadwrite -lmfuuid -lole32 -loleaut32 -lstrmiids -luuid -ld3d11 -ldxgi -ldxguid -lmf"
x86_64-w64-mingw32-gcc -O2 -Wall probe.c -o probe.exe -static -municode $LIBS
i686-w64-mingw32-gcc -O2 -Wall probe.c -o probe32.exe -static -municode $LIBS
