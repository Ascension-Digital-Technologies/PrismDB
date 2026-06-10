#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ROOT_DIR="${1:-$ROOT/data/soak}"
ITER="${2:-100}"
ROWS="${3:-8}"
MODE="${4:-short}"
cmake -S "$ROOT" -B "$ROOT/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SUPPRESS_REGENERATION=ON
cmake --build "$ROOT/build" --target prismdb_soak
"$ROOT/build/prismdb_soak" --root "$ROOT_DIR" --iterations "$ITER" --rows "$ROWS" --mode "$MODE"
