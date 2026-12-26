#!/bin/bash
# FFmpeg and GStreamer x86_64: Wine decodes every video and compressed sound (Media Foundation,
# DirectShow, WMV) through winegstreamer. Without them, cutscenes are black or the game stops.
# Both are LGPL builds with only what winegstreamer uses: the demuxers and parsers come from
# GStreamer, the decoders from FFmpeg.
set -euo pipefail
source "$(dirname "$0")/env.sh"

NASM_VERSION="3.02"
NASM_SHA256="87336eba53b4acfe917424ab5d500d2b0054d9f5148d35c2273ccf2cfb712f0d"
FFMPEG_TAG="n8.1.4"
GSTREAMER_TAG="1.28.10"

mkdir -p "$SRC_DIR" "$BUILD_DIR" "$TOOLCHAINS_DIR"

# FFmpeg writes its x86 SIMD code for nasm; without it 1080p video does not decode in real time.
if [ ! -x "$TOOLCHAINS_DIR/nasm/bin/nasm" ]; then
  mkdir -p "$BUILD_DIR/nasm"
  cd "$BUILD_DIR/nasm"
  curl -fSL "https://www.nasm.us/pub/nasm/releasebuilds/$NASM_VERSION/nasm-$NASM_VERSION.tar.xz" -o nasm.tar.xz
  echo "$NASM_SHA256  nasm.tar.xz" | shasum -a 256 -c -
  tar -xf nasm.tar.xz --strip-components 1
  ./configure --prefix="$TOOLCHAINS_DIR/nasm"
  make -j"$JOBS"
  make install
fi
export PATH="$TOOLCHAINS_DIR/nasm/bin:$PATH"

if [ ! -d "$SRC_DIR/ffmpeg" ]; then
  git clone --depth 1 --branch "$FFMPEG_TAG" https://github.com/FFmpeg/FFmpeg.git "$SRC_DIR/ffmpeg"
fi
if [ ! -d "$SRC_DIR/gstreamer" ]; then
  git clone --depth 1 --branch "$GSTREAMER_TAG" https://gitlab.freedesktop.org/gstreamer/gstreamer.git "$SRC_DIR/gstreamer"
fi

VIDEO_DECODERS=h264,mpeg2video,mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,h263,mjpeg,vc1,wmv1,wmv2,wmv3,vp8,vp9
AUDIO_DECODERS=aac,aac_latm,ac3,adpcm_ima_wav,adpcm_ms,flac,mp2float,mp3,mp3float,opus,wmalossless,wmapro,wmav1,wmav2,wmavoice

mkdir -p "$BUILD_DIR/ffmpeg"
cd "$BUILD_DIR/ffmpeg"
if [ ! -f ffbuild/config.mak ]; then
  "$SRC_DIR/ffmpeg/configure" \
    --prefix="$DEPS_DIR" \
    --cc="clang -arch x86_64" --arch=x86_64 --target-os=darwin --enable-cross-compile \
    --enable-shared --disable-static \
    --disable-everything --disable-autodetect --disable-programs --disable-doc --disable-debug \
    --disable-avdevice --disable-swscale --disable-network \
    --enable-decoder="$VIDEO_DECODERS,$AUDIO_DECODERS"
fi
make -j"$JOBS"
make install

# GStreamer goes into one library with its plugins inside: no plugin folder to find at run time,
# no scanner process and no registry file in the home folder of the user.
cat > "$BUILD_DIR/gstreamer-cross.ini" <<INI
[binaries]
c = ['clang', '-arch', 'x86_64']
cpp = ['clang++', '-arch', 'x86_64']
objc = ['clang', '-arch', 'x86_64']
objcpp = ['clang++', '-arch', 'x86_64']
ar = 'ar'
strip = 'strip'
pkg-config = 'pkg-config'
[properties]
needs_exe_wrapper = false
pkg_config_libdir = '$DEPS_DIR/lib/pkgconfig'
[host_machine]
system = 'darwin'
subsystem = 'macos'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
INI

# Meson asks the glib of the building machine where its code generators are. They are Python scripts, the same for
# every architecture, so this points at the ones of the x86_64 build instead of building glib a second time.
mkdir -p "$BUILD_DIR/gstreamer-native"
cat > "$BUILD_DIR/gstreamer-native/glib-2.0.pc" <<INI
glib_mkenums=$BUILD_DIR/gstreamer/subprojects/glib-2.86.3/gobject/glib-mkenums
glib_genmarshal=$BUILD_DIR/gstreamer/subprojects/glib-2.86.3/gobject/glib-genmarshal
Name: glib
Description: code generators of glib
Version: 2.86.3
INI
cat > "$BUILD_DIR/gstreamer-native.ini" <<INI
[properties]
pkg_config_libdir = '$BUILD_DIR/gstreamer-native'
INI

# With the automatic options off, the library gets exactly the plugins that are enabled here.
STAGE_DIR="$BUILD_DIR/gstreamer-stage"
if [ ! -f "$BUILD_DIR/gstreamer/build.ninja" ]; then
  meson setup "$BUILD_DIR/gstreamer" "$SRC_DIR/gstreamer" \
    --cross-file "$BUILD_DIR/gstreamer-cross.ini" --native-file "$BUILD_DIR/gstreamer-native.ini" \
    --prefix "$STAGE_DIR" --libdir lib \
    --buildtype release --default-library static -Db_ndebug=true \
    -Dauto_features=disabled -Dglib:tests=false \
    -Dgst-full=enabled \
    -Dgst-full-libraries=gstreamer-base-1.0,gstreamer-video-1.0,gstreamer-audio-1.0,gstreamer-tag-1.0 \
    -Dgpl=disabled -Dlibav=enabled -Dorc=enabled \
    -Dgstreamer:registry=false -Dgstreamer:tracer_hooks=false \
    -Dgst-plugins-base:{typefind,playback,audioconvert,audioresample,videoconvertscale,ogg,vorbis}=enabled \
    -Dgst-plugins-good:{isomp4,avi,matroska,wavparse,id3demux,audioparsers,videofilter,deinterlace}=enabled \
    -Dgst-plugins-bad:{mpegdemux,mpegtsdemux,videoparsers}=enabled \
    -Dgst-plugins-ugly:asfdemux=enabled
fi
meson compile -C "$BUILD_DIR/gstreamer" -j "$JOBS"
meson install -C "$BUILD_DIR/gstreamer"

# Wine's configure asks for the separate libraries of GStreamer; all of them are the one above.
cp -R "$STAGE_DIR"/include/{gstreamer-1.0,glib-2.0} "$DEPS_DIR/include/"
cp "$STAGE_DIR/lib/glib-2.0/include/glibconfig.h" "$DEPS_DIR/include/glib-2.0/"
cp "$STAGE_DIR/lib/libgstreamer-full-1.0.dylib" "$DEPS_DIR/lib/"
install_name_tool -id "$DEPS_DIR/lib/libgstreamer-full-1.0.dylib" "$DEPS_DIR/lib/libgstreamer-full-1.0.dylib"
ln -sf libgstreamer-full-1.0.dylib "$DEPS_DIR/lib/libgstreamer-1.0.dylib"
for package in gstreamer gstreamer-video gstreamer-audio gstreamer-tag; do
  cat > "$DEPS_DIR/lib/pkgconfig/$package-1.0.pc" <<INI
Name: $package
Description: part of libgstreamer-full
Version: $GSTREAMER_TAG
Cflags: -I$DEPS_DIR/include/gstreamer-1.0 -I$DEPS_DIR/include/glib-2.0
Libs: -L$DEPS_DIR/lib -lgstreamer-full-1.0
INI
done
