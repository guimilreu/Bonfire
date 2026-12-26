#!/bin/bash
# Generates the sample files that probe.c knows how to check. Needs an ffmpeg with libx264, libvpx and libmp3lame.
# Usage: make-samples.sh FOLDER
set -euo pipefail
OUT="$1"
mkdir -p "$OUT"

# Three seconds: a white strip on top, and below it two colors that change every second. A 440 Hz tone in the sound.
second() { echo "color=$1:s=320x360:r=30:d=1[l$3];color=$2:s=320x360:r=30:d=1[r$3];[l$3][r$3]hstack,drawbox=0:0:640:48:white:fill[s$3]"; }
VIDEO="$(second red blue 0);$(second lime red 1);$(second blue lime 2);[s0][s1][s2]concat=n=3,format=yuv420p[v]"

make() {
  local name="$1"
  shift
  ffmpeg -hide_banner -loglevel error -y -filter_complex "$VIDEO;sine=440:r=44100:d=3,volume=4,aformat=channel_layouts=stereo[a]" \
    -map "[v]" -map "[a]" "$@" "$OUT/$name"
}
sound() {
  local name="$1"
  shift
  ffmpeg -hide_banner -loglevel error -y -f lavfi -i "sine=440:r=44100:d=3,volume=4,aformat=channel_layouts=stereo" "$@" "$OUT/$name"
}

make h264-aac.mp4 -c:v libx264 -b:v 2M -c:a aac -b:a 160k
make wmv2-wmav2.wmv -c:v wmv2 -b:v 4M -c:a wmav2 -b:a 160k
make wmv1-wmav1.wmv -c:v wmv1 -b:v 4M -c:a wmav1 -b:a 160k
make mpeg1-mp2.mpg -c:v mpeg1video -b:v 4M -c:a mp2 -b:a 192k -f mpeg
make mpeg2-mp2.mpg -c:v mpeg2video -b:v 4M -c:a mp2 -b:a 192k -f vob
make mpeg4-mp3.avi -c:v mpeg4 -vtag XVID -b:v 4M -c:a libmp3lame -b:a 160k
make vp8-vorbis.webm -c:v libvpx -b:v 2M -c:a vorbis -strict experimental
make vp9-opus.webm -c:v libvpx-vp9 -b:v 2M -c:a libopus -ar 48000
sound tone.mp3 -c:a libmp3lame -b:a 160k
sound tone.wma -c:a wmav2 -b:a 160k
sound tone.ogg -c:a vorbis -strict experimental
sound tone.m4a -c:a aac -b:a 160k
