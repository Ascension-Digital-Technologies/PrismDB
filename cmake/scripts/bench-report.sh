#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$ROOT/build"
ROWS="${1:-5000}"
BATCH="${2:-1000}"
REPORT_DIR="${3:-$ROOT/reports}"
cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SUPPRESS_REGENERATION=ON
cmake --build "$BUILD" --target prismdb_bench_report
"$BUILD/prismdb_bench_report" "$ROWS" "$BATCH" "$REPORT_DIR"
echo "reports written to $REPORT_DIR"
