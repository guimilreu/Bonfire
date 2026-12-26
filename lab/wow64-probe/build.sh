#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
i686-w64-mingw32-gcc -O2 -Wall probe.c -o probe.exe -lddraw
