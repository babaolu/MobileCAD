#!/usr/bin/env bash
# Builds and runs the laptop tests. Usage: bash tests/run.sh   (MOBILECAD_JOBS=n limits the build)
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S tests -B build-tests -G Ninja >/dev/null
ninja -C build-tests -j "${MOBILECAD_JOBS:-2}"
ctest --test-dir build-tests --output-on-failure -j "${MOBILECAD_TEST_JOBS:-4}"
