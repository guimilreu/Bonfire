#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
x86_64-w64-mingw32-g++ -O2 -Wall probe.cpp -o probe.exe -static -ld3d12 -ldxgi -ldxguid -luuid
