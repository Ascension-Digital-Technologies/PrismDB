# Performance

PrismDB's performance direction is centered on reducing hot-path overhead while keeping durability and recovery behavior explicit.

## Current performance foundations

- Append-oriented table storage.
- WAL and checkpoint lifecycle.
- Persistent equality indexes for primary, unique, and secondary indexed columns.
- Indexed point lookups and targeted row reads.
- Projection-aware scans that avoid unnecessary full-row materialization.
- Vectorized numeric filter paths with runtime SIMD dispatch.
- Worker/tile scan helpers for larger result sets.
- Plan cache and cache-manager modules.
- WAL group commit and write-pipeline foundations.
- Benchmark history and regression gate scripts.

## Build note

The CMake build now compiles shared engine sources once into `prismdb_engine` and links application/test targets against it. This makes local and CI builds cleaner and avoids repeatedly compiling the full engine for each binary.

## Hot-path priorities

1. Keep compatibility code out of the storage/query core.
2. Prefer batched WAL/table/index operations for write-heavy paths.
3. Avoid per-row heap allocation in scans, protocol encoding, and mutation paths.
4. Keep index fetches targeted and cache-aware.
5. Preserve transaction visibility correctness when optimizing physical layout.

## Benchmarking guidance

Use benchmark results comparatively on the same machine, compiler, build type, dataset size, and storage device. Do not compare a debug build to a release build or an in-memory temp path to a real disk path.
