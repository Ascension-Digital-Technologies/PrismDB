#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${PRISMDB_BUILD_DIR:-$ROOT/build}"
CONFIG="${PRISMDB_CONFIG:-Release}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"
ROWS="${1:-10000}"

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE="$CONFIG" -DPRISMDB_BUILD_BENCHMARKS=ON
cmake --build "$BUILD" --config "$CONFIG" -j "$JOBS" --target prismdb_benchmark_suite
"$ROOT/bin/prismdb_bench" "$ROWS"
"$ROOT/bin/prismdb_perf_foundation"
