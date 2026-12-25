#!/bin/bash
# Builds Bonfire.app with the engine inside and installs it in /Applications.
# The installed app no longer needs this folder to run.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SOURCE="$ROOT/.build/Bonfire.app"
TARGET="/Applications/Bonfire.app"

"$ROOT/app/bundle.sh" >/dev/null

mkdir -p "$TARGET"
rsync -a --delete --exclude "Contents/Resources/engine" "$SOURCE/" "$TARGET/"
# Headers, link libraries, and manuals are only useful for compiling against Wine.
rsync -a --delete --exclude "include" --exclude "*.a" --exclude "share/man" \
  "$ROOT/runtime/dist/" "$TARGET/Contents/Resources/engine/"

touch "$TARGET"
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$TARGET"
echo "$TARGET"
