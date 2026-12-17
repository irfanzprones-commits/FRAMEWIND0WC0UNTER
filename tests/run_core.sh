#!/bin/sh
# The core tests only (recording, file format, formats, trace, metrics). SAN=1 adds AddressSanitizer + UBSan. tests/run.sh runs this first.
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/gdfwr_tests"
${CXX:-g++} -std=c++23 -O1 -g ${SAN:+-fsanitize=address,undefined -fno-sanitize-recover=undefined} -Wall -Wextra -Isrc tests/test_core.cpp src/core/*.cpp src/analysis/*.cpp -o "$OUT"
"$OUT"
