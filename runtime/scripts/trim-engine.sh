#!/bin/bash
# Leaves in the engine only what runs games. It has to be the last step: the other builds need the headers and
# import libraries that it removes, and `make install` puts everything back.
# Usage: trim-engine.sh [ENGINE_FOLDER]
set -euo pipefail
source "$(dirname "$0")/env.sh"

ENGINE="${1:-$DIST_DIR}"
WINEBUILD="$BUILD_DIR/wine/tools/winebuild/winebuild"
[ -x "$ENGINE/bin/wineserver" ] || { echo "not an engine: $ENGINE" >&2; exit 1; }
[ -x "$WINEBUILD" ] || { echo "winebuild is missing: run build-wine.sh first" >&2; exit 1; }
before="$(du -sm "$ENGINE" | cut -f1)"

# Tools and files to build programs for Wine.
rm -rf "${ENGINE:?}/include" "${ENGINE:?}/share/man"
for tool in function_grep.pl msidb widl winebuild winecpp winedump wineg++ winegcc winemaker wmc wrc; do
  rm -f "${ENGINE:?}/bin/$tool"
done
find "$ENGINE/lib/wine" -name '*.a' -delete

# Reference assemblies: a compiler reads them, a program never loads them.
for assemblies in "$ENGINE"/share/wine/mono/wine-mono-*/lib/mono/*-api; do
  [ -d "$assemblies" ] && rm -rf "$assemblies"
done

# Stripping rewrites the header where Wine keeps the mark of its own DLLs; winebuild writes the mark again.
# Without it, Wine treats them as DLLs of the game.
for arch in x86_64 i386; do
  [ "$arch" = i386 ] && strip=i686-w64-mingw32-strip || strip=x86_64-w64-mingw32-strip
  marked=()
  while IFS= read -r -d '' file; do
    [ "$(dd if="$file" bs=1 skip=64 count=16 2>/dev/null)" = "Wine builtin DLL" ] && marked+=("$file")
  done < <(find "$ENGINE/lib/wine/$arch-windows" "$ENGINE/lib/wine/dxvk/$arch-windows" -type f -print0 2>/dev/null)
  "$WINEBUILD" --builtin --strip-cmd="$strip" "${marked[@]}"
done

# Changing a Mach-O file breaks its signature, and macOS kills a process that loads it.
while IFS= read -r -d '' file; do
  file -b "$file" | grep -q '^Mach-O' || continue
  strip -x "$file" 2>/dev/null
  codesign --force --sign - "$file" 2>/dev/null
done < <(find "$ENGINE/bin" "$ENGINE/lib" -type f \( -perm +111 -o -name '*.so' -o -name '*.dylib' \) ! -path '*-windows/*' -print0)

echo "$ENGINE: $before MB -> $(du -sm "$ENGINE" | cut -f1) MB"
