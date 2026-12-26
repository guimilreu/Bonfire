#!/bin/bash
# Writes the files of a release in build/: the app with the engine inside, the sources that the LGPL asks for, and
# their checksums. The engine takes too long to build on GitHub, so this runs on a Mac that already has it.
# Usage: app/package.sh <version>
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:?usage: app/package.sh <version>}"
OUT="$ROOT/build"

"$ROOT/runtime/scripts/collect-licenses.sh"
mkdir -p "$OUT"
TARGET="$OUT/Bonfire.app" "$ROOT/app/install.sh" "$VERSION"

cd "$OUT"
rm -f Bonfire.zip Bonfire-engine-source.tar.xz SHA256SUMS
ditto -c -k --keepParent Bonfire.app Bonfire.zip
# Each folder has our changes in it already; the scripts and the patches come along to build it again.
tar --exclude .git --options xz:threads=0 -cJf Bonfire-engine-source.tar.xz -C "$ROOT/runtime" \
  scripts patches src/wine src/dxmt src/ffmpeg src/gstreamer src/gnutls src/nettle src/gmp
# A second copy with the same identity could open in place of the installed one.
rm -rf Bonfire.app
shasum -a 256 Bonfire.zip Bonfire-engine-source.tar.xz > SHA256SUMS
ls -lh Bonfire.zip Bonfire-engine-source.tar.xz
