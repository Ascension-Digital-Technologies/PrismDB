# Benchmarks

PrismDB includes benchmark targets for quick local checks and release-candidate validation.

## Quick benchmark

```bash
scripts/linux/bench.sh 10000
```

Windows:

```bat
scripts\windows\bench.bat 10000
```

## Manual benchmark build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPRISMDB_BUILD_BENCHMARKS=ON
cmake --build build --target prismdb_bench prismdb_bench_report prismdb_perf_foundation -j
./bin/prismdb_bench 10000
./bin/prismdb_perf_foundation
```

## What the benchmark suite covers

- Insert throughput.
- Indexed equality lookup behavior.
- Indexed range lookup behavior.
- Foreground compaction cost.
- Performance foundation checks used by the release gate.

## Interpreting results

Benchmark numbers are environment-specific. Capture the compiler, CPU, storage device, build type, dataset size, and relevant environment variables with any published result.
