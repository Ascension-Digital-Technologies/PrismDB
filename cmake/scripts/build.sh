#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${PRISMDB_BUILD_DIR:-$ROOT/build}"
CONFIG="${PRISMDB_CONFIG:-Release}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE="$CONFIG"
if [ "$#" -eq 0 ]; then
  cmake --build "$BUILD" --config "$CONFIG" -j "$JOBS"
else
  cmake --build "$BUILD" --config "$CONFIG" -j "$JOBS" --target "$@"
fi
