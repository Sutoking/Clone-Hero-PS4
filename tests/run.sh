#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
inc="${OO_PS4_TOOLCHAIN:?Set OO_PS4_TOOLCHAIN}/include"
mkdir -p build
"${CXX:-c++}" -std=c++17 -pthread -O2 -Wall -Wextra -idirafter "$inc" -idirafter "$inc/orbis/_types" tests/input.cpp -o build/input-tests
build/input-tests
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra tests/feel.cpp -o build/feel-tests
build/feel-tests
