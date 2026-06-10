# PrismDB MySQL Protocol Tests

Current primary smoke assets:

- `mysql_client_smoke.py` — original handshake smoke.
- `mysql_client_compat_v59.py` — v59 protocol v2 smoke.
- `mysql_client_compat_v60.py` — v60 protocol v3/source and optional live smoke.

Run source-level smoke without launching the server:

```bash
python3 tests/mysql_protocol/mysql_client_compat_v60.py --source-root . --json-out reports/mysql-client-compat-v60.json
```

Run optional live smoke after starting `prismdb-mysql`:

```bash
cmake --build build --target prismdb-mysql
./build/prismdb-mysql --host 127.0.0.1 --port 3307
python3 tests/mysql_protocol/mysql_client_compat_v60.py --live --host 127.0.0.1 --port 3307
```
