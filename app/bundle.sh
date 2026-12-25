#!/bin/bash
# Builds Bonfire.app from the SwiftPM build.
# The app stays inside the checkout because the engine is found by going up from the executable.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/.build/Bonfire.app"

swift build --package-path "$ROOT" -c release --product BonfireApp

mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$ROOT/.build/release/BonfireApp" "$APP/Contents/MacOS/Bonfire"
cp "$ROOT/app/Info.plist" "$APP/Contents/Info.plist"
# The icon is a layered Icon Composer document; actool produces the Assets.car that macOS 26
# draws with glass and light, and an .icns for older systems.
xcrun actool "$ROOT/app/Bonfire.icon" --compile "$APP/Contents/Resources" --app-icon Bonfire \
  --platform macosx --minimum-deployment-target 15.0 \
  --output-partial-info-plist "$ROOT/.build/icon-partial.plist" >/dev/null
# Unless the date of the bundle changes, Finder and the Dock keep showing the icon they had cached.
touch "$APP"
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP"
echo "$APP"
