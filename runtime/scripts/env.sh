# Paths and tools shared by the build scripts. Use with `source`.
RUNTIME_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC_DIR="$RUNTIME_DIR/src"
BUILD_DIR="$RUNTIME_DIR/build"
TOOLCHAINS_DIR="$RUNTIME_DIR/toolchains"
# deps: x86_64 unix libraries that Wine loads; dist: final installation of the engine
DEPS_DIR="$RUNTIME_DIR/deps"
DIST_DIR="$RUNTIME_DIR/dist"

WINE_TAG="wine-11.0"
# Commit of the main DXMT branch that our `bonfire` branch is based on.
DXMT_REF="f9bff574266e135291e00099de2268738b1f72ce"
LLVM_TAG="llvmorg-15.0.7"
FREETYPE_TAG="VER-2-13-3"
MONO_VERSION="10.4.1"
GMP_VERSION="6.3.0"
NETTLE_VERSION="3.10.2"
GNUTLS_VERSION="3.8.10"

# The bison of macOS is 2.3; Wine needs 3.0 or newer.
export PATH="/opt/homebrew/opt/bison/bin:$PATH"
JOBS="${JOBS:-$(sysctl -n hw.ncpu)}"
export CMAKE_BUILD_PARALLEL_LEVEL="$JOBS"
# Otherwise the engine only opens on the macOS that built it, or newer.
export MACOSX_DEPLOYMENT_TARGET=15.0
