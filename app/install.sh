#!/bin/bash
# Builds Bonfire.app with the engine inside and installs it in /Applications.
# The installed app no longer needs this folder to run.
# Usage: app/install.sh [version]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SOURCE="$ROOT/.build/Bonfire.app"
TARGET="${TARGET:-/Applications/Bonfire.app}"

"$ROOT/app/bundle.sh" "$@" >/dev/null

mkdir -p "$TARGET"
rsync -a --delete --exclude "Contents/Resources/engine" "$SOURCE/" "$TARGET/"
rsync -a --delete "$ROOT/runtime/dist/" "$TARGET/Contents/Resources/engine/"

# Over the engine too: macOS calls a downloaded app damaged when its signature does not cover everything inside.
codesign --force --sign - "$TARGET"
codesign --verify --strict "$TARGET"

touch "$TARGET"
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$TARGET"
echo "$TARGET"
