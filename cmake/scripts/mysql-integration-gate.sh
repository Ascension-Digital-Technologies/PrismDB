#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")/../.."
python3 cmake/scripts/mysql-integration-gate-v61.py "$@"
