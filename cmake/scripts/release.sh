#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${PRISMDB_BUILD_DIR:-$ROOT/build-release}"
CONFIG="${PRISMDB_CONFIG:-Release}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE="$CONFIG"
cmake --build "$BUILD" --config "$CONFIG" -j "$JOBS" --target prismdb prismdb-admin prismdb-server prismdb_tests prismdb_bench
ctest --test-dir "$BUILD" --output-on-failure
python3 "$ROOT/cmake/scripts/package-release-v131.py"
