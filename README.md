# PrismDB

PrismDB is a C++20 database engine focused on a compact core, durable append-oriented storage, index-assisted query execution, operational tooling, and a MySQL-compatible listener for external client integration.

**Current release candidate:** `1.6.0-rc1-v131-stable-release-candidate`

## What is included

- C++20 storage engine with table files, WAL, checkpoints, compaction, tombstones, indexes, audit records, and recovery gates.
- Query pipeline with lexer, parser, binder, planner, executor, joins, aggregates, projections, vectorized scans, and cache-aware fast paths.
- Runtime modules for sessions, worker pools, metrics, MVCC, write pipelining, plan cache, WAL group commit, hardening, and auto-tuning.
- CLI, admin CLI, TCP server, web admin target, MySQL-compatible server, MySQL tool, and MySQL bridge.
- Cross-platform CMake build for Linux and Windows.
- Installer/service assets for Windows and Linux.
- GitHub-ready CI, issue templates, PR template, release gates, and packaging scripts.

## Repository layout

```text
.github/             GitHub Actions, issue templates, PR template
cmake/scripts/       Internal release, compatibility, soak, and validation gates
data/config/         Example runtime configuration
data/examples/       AQL and SQL compatibility examples
data/webadmin/       Embedded web admin frontend asset
include/PrismDB/     Public/project headers
installer/           Windows and Linux install/service assets
scripts/linux/       User-facing Linux workflow scripts
scripts/windows/     User-facing Windows workflow scripts
src/                 Engine, runtime, server, admin, webadmin, MySQL integration
tests/               Unit, conformance, fuzz, crash, soak, production, and benchmark tests
```

Generated build output is written to `build/` and final executables are written to `bin/`.

## Quick start

Linux/macOS-like shells:

```bash
scripts/linux/build.sh
scripts/linux/test.sh
scripts/linux/bench.sh 10000
```

Windows Developer Command Prompt or PowerShell:

```bat
scripts\windows\build.bat
scripts\windows\test.bat
scripts\windows\bench.bat 10000
```

Manual CMake flow:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target prismdb prismdb-admin prismdb-server prismdb_tests prismdb_conformance -j
ctest --test-dir build --output-on-failure
```

## Running

Interactive shell:

```bash
./bin/prismdb
```

Server targets:

```bash
./bin/prismdb-server
./bin/prismdb-webadmin
./bin/prismdb-mysql data/config/mysql.toml
```

On Windows, use the matching `.exe` files under `bin\`.

## Release checks

For the final release-candidate gate:

```bash
scripts/linux/release-gate.sh
```

Windows:

```bat
scripts\windows\release-gate.bat
```

The gate writes fresh generated output under `reports/`. Generated reports are intentionally ignored by Git so the repository stays clean.

## Documentation

Start here:

- [Build and run](docs/BUILD-RUN.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Installation](docs/INSTALLATION.md)
- [Operations](docs/OPERATIONS.md)
- [MySQL compatibility](docs/MYSQL-COMPATIBILITY.md)
- [Performance](docs/PERFORMANCE.md)
- [Benchmarks](docs/BENCHMARKS.md)
- [Security](docs/SECURITY.md)
- [Release candidate notes](docs/RELEASE-CANDIDATE-v131.md)

Older milestone notes are kept under `docs/archive-pre-v131/` for historical context.

## Production note

This is a stable release-candidate source package. Before production deployment, run the long-soak and recovery matrix scripts on target hardware with real disks, real TLS certificates, realistic datasets, and external clients that match the planned deployment environment.
