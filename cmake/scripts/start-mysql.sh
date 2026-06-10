#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="$ROOT/build/prismdb-mysql"
if [ ! -x "$BIN" ]; then
  echo "prismdb-mysql not built. Run: cmake --build build --target prismdb-mysql" >&2
  exit 1
fi
exec "$BIN" --host "${PRISMDB_MYSQL_HOST:-127.0.0.1}" --port "${PRISMDB_MYSQL_PORT:-3307}" --data "${PRISMDB_DATA:-data/default}"
