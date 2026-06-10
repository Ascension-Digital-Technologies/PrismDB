#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="${PRISMDB_WEBADMIN_BIN:-$ROOT/build/prismdb-webadmin}"
DB_PATH="${1:-$ROOT/data/default}"
PORT="${2:-8787}"
WEB_ROOT="${3:-$ROOT/data/webadmin}"
if [ ! -x "$BIN" ]; then
  echo "Missing $BIN. Run cmake/scripts/build.sh first. Set PRISMDB_WEBADMIN_TOKEN or PRISMDB_WEBADMIN_ALLOW_NO_AUTH=1 before starting."
  exit 1
fi
exec "$BIN" "$DB_PATH" "$PORT" "$WEB_ROOT"
