#!/bin/bash
# Wine x86_64 (runs under Rosetta) with 32-bit and 64-bit PE.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$BUILD_DIR/wine"
cd "$BUILD_DIR/wine"

# Restricted PKG_CONFIG_LIBDIR: Homebrew in /opt/homebrew is arm64 and must not be linked.
# Explicit CC: even in an x86_64 shell, Apple's clang produces arm64 by default.
if [ ! -f Makefile ]; then
  arch -x86_64 env \
    CC="clang -arch x86_64" \
    CXX="clang++ -arch x86_64" \
    PKG_CONFIG_LIBDIR="$DEPS_DIR/lib/pkgconfig" \
    CPPFLAGS="-I$DEPS_DIR/include" \
    LDFLAGS="-L$DEPS_DIR/lib" \
    "$SRC_DIR/wine/configure" \
      --prefix="$DIST_DIR" \
      --enable-archs=i386,x86_64 \
      --disable-tests \
      --without-x
fi
arch -x86_64 make -j"$JOBS"
arch -x86_64 make install -j"$JOBS"

# Wine opens FreeType and gnutls at run time; the engine has to load them from inside itself.
cp -a "$DEPS_DIR"/lib/*.dylib "$DIST_DIR/lib/"
