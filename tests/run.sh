#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
inc="${OO_PS4_TOOLCHAIN:?Set OO_PS4_TOOLCHAIN}/include"
mkdir -p build
"${CXX:-c++}" -std=c++17 -pthread -O2 -Wall -Wextra -idirafter "$inc" -idirafter "$inc/orbis/_types" tests/input.cpp -o build/input-tests
build/input-tests
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra tests/feel.cpp -o build/feel-tests
build/feel-tests
if [[ -f dr_wav.h ]]; then
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
    "${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra tests/miss_wav.cpp -o build/miss-wav-tests
    build/miss-wav-tests "$tmp"
else
    echo 'SKIP   stereo WAV tests require dr_wav.h from the PS4 build'
fi
"${CXX:-c++}" -std=c++17 -O2 -pthread -Wall -Wextra tests/media.cpp -o build/media-tests
build/media-tests
for suite in calibration menu audio_options highway_options encore screens; do
    "${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra "tests/$suite.cpp" -o "build/$suite-tests"
    "build/$suite-tests"
done
