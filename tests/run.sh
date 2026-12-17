#!/bin/sh
# Builds and runs the Geode-free tests: the core (recording, file format, formats, trace, metrics), the analysis library, and the integration of
# analysis results with the rest of the mod. Needs only a C++23 compiler (g++ 13+, clang 17+). SAN=1 adds AddressSanitizer + UBSan.
# The test programs are written to $TMPDIR (default /tmp).
set -e
cd "$(dirname "$0")/.."
sh tests/run_core.sh
sh tests/run_view.sh
sh tests/run_analysis.sh
