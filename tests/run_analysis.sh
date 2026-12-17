#!/bin/sh
# Builds and runs the tests of the analysis library (src/analysis). Needs only a C++23 compiler. They test the LOGIC against a toy game (tests/ToyGame.hpp),
# not Geometry Dash: see docs/ANALYSIS_STATUS.md for what that does and does not prove. The program is written to $TMPDIR (default /tmp).
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/gdfwr_analysis_tests"
${CXX:-g++} -std=c++23 -O1 -g ${SAN:+-fsanitize=address,undefined -fno-sanitize-recover=undefined} -Wall -Wextra -Wpedantic -Wshadow -Isrc -Itests tests/test_analysis_*.cpp src/analysis/*.cpp src/core/Util.cpp -o "$OUT"
"$OUT"
