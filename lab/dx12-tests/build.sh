#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
x86_64-w64-mingw32-g++ -std=c++20 -O2 -Wall -Wno-unknown-pragmas tests.cpp -o tests.exe -static -ld3d12 -ldxgi -ldxguid -luuid
