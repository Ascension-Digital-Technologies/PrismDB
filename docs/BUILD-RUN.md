# Build and Run

PrismDB uses CMake and requires a C++20-capable compiler.

## Requirements

- CMake 3.20 or newer.
- GCC, Clang, or MSVC with C++20 support.
- Python 3 for release gates and compatibility scripts.

## Build scripts

Linux/macOS-like shells:

```bash
scripts/linux/build.sh
```

Windows:

```bat
scripts\windows\build.bat
```

Both scripts configure `build/` and write executables to `bin/`.

## Manual CMake

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Useful build options:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DPRISMDB_BUILD_MYSQL=ON \
  -DPRISMDB_BUILD_TESTS=ON \
  -DPRISMDB_BUILD_BENCHMARKS=ON
```

## Tests

```bash
scripts/linux/test.sh
```

Or manually:

```bash
cmake --build build --target prismdb_tests prismdb_conformance -j
ctest --test-dir build --output-on-failure
```

## Benchmarks

```bash
scripts/linux/bench.sh 10000
```

Windows:

```bat
scripts\windows\bench.bat 10000
```

## Running binaries

```bash
./bin/prismdb
./bin/prismdb-admin
./bin/prismdb-server
./bin/prismdb-webadmin
./bin/prismdb-mysql data/config/mysql.toml
```

Windows equivalents are under `bin\` with `.exe` suffixes.
