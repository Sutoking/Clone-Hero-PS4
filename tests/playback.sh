#!/usr/bin/env bash
# Replay a local, constant-rate H.264 song video on Linux after build_pkg.sh.
# Use the patched PS4 decoder sources. Never copy a song video into the tree.
set -eu
clip="$(realpath "${1:?Pass a path to an H.264 MP4}")"
cd "$(dirname "$0")/.."
codec="$PWD/openh264-2.4.1/codec"
out="$PWD/build/replay"
mkdir -p "$out"
includes=(-I"$codec/api/wels" -I"$codec/common/inc" -I"$codec/decoder/core/inc" -I"$codec/decoder/plus/inc")
flags=(-std=c++17 -O3 -msse4.1 -pthread -include semaphore.h)
"${CXX:-c++}" "${flags[@]}" "${includes[@]}" \
  "$codec"/common/src/*.cpp "$codec"/decoder/core/src/*.cpp \
  "$codec/decoder/plus/src/welsDecoderExt.cpp" tests/playback.cpp -o "$out/playback"
"$out/playback" "$clip"
