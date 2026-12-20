V7 HARDWARE LAB - HEVC ON A BASE PS4 (VHEV00001)
================================================
Research (NEXT2). Never tried before: hardware HEVC decoding on a base / Slim PS4 (public reports: PS4 Pro only).
Built from V7 Hardware Validation Suite 1 (same engine, journal, quarantine), V7 Player's package profile.
Tests: H.264 smoke, then HEVC Main 1080p / 1440p / 2160p: whole pictures checked against PC SHA-256 references,
decode speed; Main10 memory queries (no Main10 decode). A 4K decoder may not fit in memory: the log says how much
it needed and what the system answered. Nothing here changes V7 Player.
NEXT4 (01.01): HEADLESS - no SDL, no Piglet, nothing on screen (the TV stays black while it runs; the lab closes
itself through the system). No export of earlier logs at start. Order: H.264 control film (proven on this console in
suite 1), then HEVC 360p, 720p, 1080p, 1440p, 2160p (from 720p up, a size only after the size below decoded
correctly). The H.264 control is also the test of the headless set-up itself: if it fails, the decoder needs
something the renderer did (the log's last BEFORE line says what), not an HEVC answer.
Run once with the USB stick inserted, V7 Player closed. After a crash or 90 s without progress: close it, start
the SAME app again (the interrupted test is quarantined, the others go on). Bring back the stick (V7-HWDIAG-* files).

Build (PC, from the repository root; CMakeLists runs patch_suite.py into the build folder, hwdec-suite-1 stays as is):
  export LC_ALL=C DOTNET_BUNDLE_EXTRACT_BASE_DIR=$(mktemp -d)   # PkgTool needs a fresh extract folder
  out=$PWD/build/hwlab-hevc   # a new folder
  toolchain/cmake/bin/cmake -G Ninja -S tests/hwlab-hevc -B $out -DCMAKE_MAKE_PROGRAM=$PWD/toolchain/ninja/ninja \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/ps4-linux.cmake -DCMAKE_BUILD_TYPE=Release
  toolchain/cmake/bin/cmake --build $out --parallel 2
Host simulation (suite 1's mock console, then the lab's own assertions): python3 -I tests/hwlab-hevc/simulate.py <new scratch dir>
(NEXT2 2026-12-16: HWLAB SIMULATION PASS, also with HWDIAG_SANITIZE=1).
