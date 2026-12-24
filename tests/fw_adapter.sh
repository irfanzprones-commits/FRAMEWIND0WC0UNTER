#!/bin/sh
# Runs the REAL adapter (src/game/FwAdapter.cpp, Bridge.cpp) and the real analysis engine against a fake game (tests/fw_adapter_test.cpp).
# It tests OUR logic, not Geometry Dash: the fake game is ours too. SAN=1 adds ASan + UBSan. The test program is written to $TMPDIR (default /tmp).
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/gdfwr_fw_adapter"
${CXX:-g++} -std=c++23 -O1 -g ${SAN:+-fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined} -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
    -Itests/syntax-stubs -Isrc -DGDFWR_VERSION='"test"' \
    tests/fw_adapter_test.cpp src/game/FwAdapter.cpp src/game/Jobs.cpp src/game/Bridge.cpp src/game/Probe.cpp src/game/FwJob.cpp src/game/Hidden.cpp src/game/Overlay.cpp src/game/State.cpp src/core/*.cpp src/analysis/*.cpp -o "$OUT"
"$OUT"
