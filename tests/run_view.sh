#!/bin/sh
# Integration tests of the analysis results with the rest of the mod (view, rings, file format, real-playback gate). SAN=1 adds ASan + UBSan.
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/gdfwr_view_tests"
${CXX:-g++} -std=c++23 -O1 -g ${SAN:+-fsanitize=address,undefined -fno-sanitize-recover=undefined} -Wall -Wextra -Wpedantic -Isrc -Itests tests/test_view.cpp src/core/*.cpp src/analysis/*.cpp -o "$OUT"
"$OUT"
