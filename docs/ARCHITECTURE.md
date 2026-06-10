# PrismDB Architecture

PrismDB is organized as a modular C++20 database engine with separate layers for storage, query processing, runtime services, administration, server protocols, and compatibility surfaces.

## High-level flow

```text
client / CLI / MySQL listener / admin tool
  -> lexer + parser
  -> binder + planner
  -> executor
  -> catalog + index + table storage
  -> WAL + checkpoints + audit + metrics
```

## Major components

| Area | Paths | Purpose |
| --- | --- | --- |
| Applications | `src/app/` | CLI, admin CLI, server, web admin, MySQL entrypoints |
| Core engine | `src/core/`, `include/PrismDB/core/` | Database lifecycle, command dispatch, transaction-facing operations |
| Query layer | `src/query/`, `include/PrismDB/query/` | Lexer, parser, AST, binder, planner, executor, joins, aggregates, scans |
| Storage | `src/storage/`, `include/PrismDB/storage/` | Table files, WAL, checkpoints, tiers, I/O helpers |
| Indexing | `src/index/`, `include/PrismDB/index/` | Persistent equality indexes and LSM/index-store foundations |
| Runtime | `src/runtime/`, `include/PrismDB/runtime/` | Sessions, workers, metrics, MVCC, cache manager, plan cache, hardening, tuning |
| Security | `src/security/`, `include/PrismDB/security/` | Auth, access control, audit, crypto/keyring scaffolding |
| Server | `src/server/`, `src/mysql/`, `src/webadmin/` | Binary protocol, TCP server, MySQL-compatible listener, web admin HTTP |
| Admin | `src/admin/`, `include/PrismDB/admin/` | Backup, restore, migration, integrity, and transfer utilities |

## Storage model

PrismDB stores table rows in append-oriented files and uses a WAL/checkpoint boundary for durability and recovery. Row payloads are encoded by the record codec and protected by integrity checks. Compaction and tombstone handling keep logical visibility separate from physical layout.

## Query model

Queries are parsed into an AST, bound against catalog metadata, planned into access paths, and executed through index-assisted or scan-oriented paths. The executor includes projection, predicate, join, aggregate, vectorized, and cache-aware paths.

## Runtime model

Runtime modules keep high-throughput work out of the command layer. The current tree includes worker pools, tile-style scan helpers, session/metrics surfaces, MVCC metadata, write pipeline support, WAL group commit, plan cache, and auto-tuning scaffolds.

## Compatibility surfaces

PrismDB exposes its native CLI/admin/server targets and a MySQL-compatible listener. The MySQL surface is intended for client compatibility testing and integration workflows while keeping compatibility-specific logic outside the core storage hot path.

## Build organization

The CMake build compiles the shared engine sources into `prismdb_engine` and links application/test targets against it. This avoids recompiling the full engine for every binary and keeps CI/release builds cleaner.
