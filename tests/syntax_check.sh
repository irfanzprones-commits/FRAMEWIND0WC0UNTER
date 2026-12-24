#!/bin/sh
# Compiles the Geode glue (game/ and ui/) against tests/syntax-stubs, a tiny hand-written imitation of the API.
# It catches typos and type errors in OUR code. It does NOT prove that the binding names exist in the real SDK.
# The version is read from mod.json, so the check always matches the project (it used to be a hard-coded string that went stale).
cd "$(dirname "$0")/.."
VER=$(sed -n 's/.*"version"[[:space:]]*:[[:space:]]*"v\{0,1\}\([0-9][0-9A-Za-z.+-]*\)".*/\1/p' mod.json | head -1)
[ -n "$VER" ] || { echo "cannot read the version from mod.json"; exit 1; }
# v0.4.8: CMakeLists.txt said 0.4.5 for three releases, and the version that the program writes into every result (GDFWR_VERSION) comes from there, not from mod.json
CMV=$(sed -n 's/^project(GDFWR VERSION \([0-9][0-9.]*\)).*/\1/p' CMakeLists.txt | head -1)
CMT=$(sed -n 's/^set(GDFWR_VERSION_TAG "\(.*\)").*/\1/p' CMakeLists.txt | head -1)
CMV="$CMV$CMT"
[ "$CMV" = "$VER" ] || { echo "CMakeLists.txt says version '$CMV' but mod.json says '$VER': the results would carry the wrong one"; exit 1; }
for f in src/game/*.cpp src/ui/*.cpp src/main.cpp; do
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" "$f" || exit 1
done
# m_extraDelta / m_resumeTimer are OPTIONAL bindings: Bridge.cpp must compile without them as well
${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
    -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_UPDATE_MEMBERS src/game/Bridge.cpp || exit 1
# the probe reads many members that only some SDKs have (all optional): it, and everything that wires it in, must compile without a single one of them as well
for f in src/game/Probe.cpp src/game/Bridge.cpp src/game/FwJob.cpp src/game/Hooks.cpp; do
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_UPDATE_MEMBERS -DGDFWR_STUB_NO_PROBE_MEMBERS "$f" || exit 1
done
# v0.4.6: the attempt counters (PlayLayer::m_attempts, GJGameLevel::m_attempts) are OPTIONAL bindings too: the restart and the lock that uses it must compile without them
for f in src/game/Bridge.cpp src/game/Jobs.cpp; do
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_ATTEMPT_MEMBERS "$f" || exit 1
done
# v0.4.11: the list of the loaded mods and their hooks (probeModsText) is optional as well, alone and together with the probe members
for f in src/game/Probe.cpp src/game/FwJob.cpp; do
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_MODLIST_MEMBERS "$f" || exit 1
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_MODLIST_MEMBERS -DGDFWR_STUB_NO_PROBE_MEMBERS -DGDFWR_STUB_NO_UPDATE_MEMBERS "$f" || exit 1
done
# v0.4.12: the hidden-state reader (Hidden.cpp) and everything that calls it read many members that only some SDKs have (all optional): without any of them it must compile too
for f in src/game/Hidden.cpp src/game/Bridge.cpp src/game/Jobs.cpp src/game/FwAdapter.cpp src/game/Probe.cpp src/game/FwJob.cpp src/game/Overlay.cpp; do
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_HIDDEN_MEMBERS "$f" || exit 1
  ${CXX:-g++} -std=c++23 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-overloaded-virtual \
      -Itests/syntax-stubs -Isrc -DGDFWR_VERSION="\"$VER\"" -DGDFWR_STUB_NO_HIDDEN_MEMBERS -DGDFWR_STUB_NO_PROBE_MEMBERS -DGDFWR_STUB_NO_UPDATE_MEMBERS -DGDFWR_STUB_NO_ATTEMPT_MEMBERS -DGDFWR_STUB_NO_MODLIST_MEMBERS "$f" || exit 1
done
echo "glue syntax OK (stub API only), version $VER"
