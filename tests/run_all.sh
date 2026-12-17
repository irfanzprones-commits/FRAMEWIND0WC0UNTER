#!/bin/sh
# Everything that can be checked WITHOUT Geometry Dash and without the Geode SDK. SAN=1 adds AddressSanitizer + UBSan to every program.
#   1. core + view + analysis library tests (src/core, src/analysis; the analysis tests use a toy game)
#   2. the real adapter (src/game/FwAdapter.cpp) and the real engine against a fake game (tests our logic only)
#   3. syntax check of all Geode glue against the stub (typos / types; NOT whether the SDK names exist)
set -e
cd "$(dirname "$0")/.."
sh tests/run.sh
sh tests/fw_adapter.sh
sh tests/syntax_check.sh
echo
echo "ALL GEODE-FREE CHECKS PASSED. Not covered: anything that needs the real game (see docs/ANALYSIS_STATUS.md)."
