#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${PRISMDB_BUILD_DIR:-$ROOT/build}"
CONFIG="${PRISMDB_CONFIG:-Release}"
CONFIG_FILE="${1:-$ROOT/data/config/mysql.toml}"
shift || true

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE="$CONFIG" -DPRISMDB_BUILD_MYSQL=ON
cmake --build "$BUILD" --config "$CONFIG" --target prismdb-mysql
exec "$ROOT/bin/prismdb-mysql" "$CONFIG_FILE" "$@"
