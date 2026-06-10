#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
rm -rf "$ROOT/build" "$ROOT"/build-* "$ROOT/bin"/* "$ROOT/dist" "$ROOT/releases"
mkdir -p "$ROOT/bin" "$ROOT/reports" "$ROOT/data/reports"
touch "$ROOT/bin/.gitkeep" "$ROOT/reports/.gitkeep" "$ROOT/data/reports/.gitkeep"
echo "PrismDB build artifacts cleaned."
