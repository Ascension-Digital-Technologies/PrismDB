#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${PRISMDB_BUILD_DIR:-$ROOT/build}"
CONFIG="${PRISMDB_CONFIG:-Release}"

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE="$CONFIG"
cmake --build "$BUILD" --config "$CONFIG" --target prismdb-server
exec "$ROOT/bin/prismdb-server" "$@"
