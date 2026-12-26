#!/bin/sh
# Integration tests of the analysis results with the rest of the mod (view, rings, file format, real-playback gate). SAN=1 adds ASan + UBSan.
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/gdfwr_view_tests"
${CXX:-g++} -std=c++23 -O1 -g ${SAN:+-fsanitize=address,undefined -fno-sanitize-recover=undefined} -Wall -Wextra -Wpedantic -Isrc -Itests tests/test_view.cpp src/core/*.cpp src/analysis/*.cpp -o "$OUT"
"$OUT"
<<<<<<< HEAD
# v0.5.0: click removal, the editor's list, Verify (the real engine against the toy game), the recordings list, the ring sound file.
EDIT="${TMPDIR:-/tmp}/gdfwr_edit_tests"
${CXX:-g++} -std=c++23 -O1 -g ${SAN:+-fsanitize=address,undefined -fno-sanitize-recover=undefined} -Wall -Wextra -Wpedantic -Isrc -Itests tests/test_edit.cpp src/core/*.cpp src/analysis/*.cpp -o "$EDIT"
"$EDIT"
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
