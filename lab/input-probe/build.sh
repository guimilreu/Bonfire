#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
x86_64-w64-mingw32-gcc -O2 -Wall probe.c -o probe.exe -static -mwindows
clang -O2 -Wall inject.c -o inject -framework ApplicationServices
