#!/bin/bash
# gmp, nettle, and gnutls x86_64: Wine uses gnutls for TLS (schannel) and cryptography (bcrypt).
# Without it, Steam and other launchers cannot open HTTPS connections.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$SRC_DIR" "$BUILD_DIR"

fetch() {
  local name="$1" url="$2"
  if [ ! -d "$SRC_DIR/$name" ]; then
    curl -fSL "$url" -o "$BUILD_DIR/$name.tar"
    mkdir -p "$SRC_DIR/$name"
    tar -xf "$BUILD_DIR/$name.tar" --strip-components 1 -C "$SRC_DIR/$name"
    rm "$BUILD_DIR/$name.tar"
  fi
}

build() {
  local name="$1"
  shift
  mkdir -p "$BUILD_DIR/$name"
  cd "$BUILD_DIR/$name"
  arch -x86_64 env \
    CC="clang -arch x86_64" \
    CXX="clang++ -arch x86_64" \
    PKG_CONFIG_LIBDIR="$DEPS_DIR/lib/pkgconfig" \
    CPPFLAGS="-I$DEPS_DIR/include" \
    LDFLAGS="-L$DEPS_DIR/lib" \
    "$SRC_DIR/$name/configure" \
      --prefix="$DEPS_DIR" \
      --host=x86_64-apple-darwin \
      --enable-shared --disable-static \
      "$@"
  arch -x86_64 make -j"$JOBS"
  arch -x86_64 make install
}

fetch gmp "https://ftp.gnu.org/gnu/gmp/gmp-$GMP_VERSION.tar.xz"
fetch nettle "https://ftp.gnu.org/gnu/nettle/nettle-$NETTLE_VERSION.tar.gz"
fetch gnutls "https://www.gnupg.org/ftp/gcrypt/gnutls/v${GNUTLS_VERSION%.*}/gnutls-$GNUTLS_VERSION.tar.xz"

# Assembly is off: configure runs under Rosetta and would detect the wrong CPU.
build gmp --disable-assembly
build nettle --disable-assembler --disable-documentation --disable-openssl
build gnutls \
  --with-included-libtasn1 --with-included-unistring \
  --without-p11-kit --without-idn --without-brotli --without-zstd --without-zlib \
  --disable-doc --disable-tests --disable-tools --disable-cxx --disable-nls
