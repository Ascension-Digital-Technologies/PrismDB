# MySQL Compatibility

PrismDB includes a MySQL-compatible listener and helper tools for integration testing with MySQL clients.

## Targets

| Target | Purpose |
| --- | --- |
| `prismdb-mysql` | MySQL-compatible listener |
| `prismdb-mysql-tool` | Import/export and compatibility helper |
| `prismdb-mysql-bridge` | Bridge path for engine integration checks |

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPRISMDB_BUILD_MYSQL=ON
cmake --build build --target prismdb-mysql prismdb-mysql-tool prismdb-mysql-bridge -j
```

## Run

```bash
./bin/prismdb-mysql data/config/mysql.toml
```

Windows:

```bat
bin\prismdb-mysql.exe data\config\mysql.toml
```

## Compatibility scripts

The detailed compatibility gates live under `cmake/scripts/`:

```bash
python3 cmake/scripts/mysql-compat-suite.py
python3 cmake/scripts/mysql-integration-gate.py
python3 cmake/scripts/mysql-external-client-matrix.py
python3 cmake/scripts/mysql-production-gate.py
```

These scripts write generated output under `reports/`.

## Scope

The MySQL listener is designed for compatibility testing and client integration against PrismDB's engine surface. Compatibility-specific behavior should remain isolated from the storage and query hot paths so native PrismDB performance work stays clean.
