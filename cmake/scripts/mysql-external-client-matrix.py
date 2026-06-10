#!/usr/bin/env python3
"""Generate PrismDB v62 external MySQL client compatibility matrix.

Default mode is safe for CI: it detects available clients/drivers and marks
missing ones as skipped. Use --require-real to fail when a real external client
is unavailable or fails.
"""
from __future__ import annotations
import argparse, json, os, pathlib, shutil, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"

CLIENTS = [
    {"id": "mysql_cli", "name": "MySQL CLI", "binary": "mysql", "kind": "binary"},
    {"id": "mariadb_cli", "name": "MariaDB CLI", "binary": "mariadb", "kind": "binary"},
    {"id": "node_mysql2", "name": "Node mysql2", "binary": "node", "kind": "node_mysql2"},
    {"id": "python_pymysql", "name": "Python PyMySQL", "kind": "python_module", "module": "pymysql"},
    {"id": "go_mysql_driver", "name": "Go database/sql MySQL driver", "binary": "go", "kind": "binary"},
    {"id": "java_jdbc", "name": "Java JDBC MySQL driver", "binary": "java", "kind": "binary"},
    {"id": "dbeaver", "name": "DBeaver", "binary": "dbeaver", "kind": "desktop"},
    {"id": "datagrip", "name": "DataGrip", "binary": "datagrip", "kind": "desktop"},
    {"id": "tableplus", "name": "TablePlus", "binary": "tableplus", "kind": "desktop"},
]

CAPABILITIES = ["connect", "authenticate", "list_databases", "list_tables", "read_schema", "select", "write_smoke", "error_packet"]


def python_module_available(name: str) -> bool:
    code = f"import importlib.util, sys; sys.exit(0 if importlib.util.find_spec({name!r}) else 1)"
    return subprocess.run([sys.executable, "-c", code], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def detect(client: dict) -> dict:
    kind = client.get("kind")
    available = False
    detail = ""
    path = None
    if kind == "python_module":
        available = python_module_available(client["module"])
        detail = "module installed" if available else "module not installed"
    else:
        path = shutil.which(client.get("binary", ""))
        available = bool(path)
        detail = path or "binary not found"
    status = "detected" if available else "skipped"
    return {"id": client["id"], "name": client["name"], "status": status, "available": available, "detail": detail, "capabilities": {c: ("not_run" if available else "skipped") for c in CAPABILITIES}}


def run_mysql_cli(host: str, port: int, user: str, password: str) -> dict:
    binary = shutil.which("mysql") or shutil.which("mariadb")
    if not binary:
        return {"available": False, "status": "skipped", "detail": "mysql/mariadb CLI unavailable"}
    cmd = [binary, "-h", host, "-P", str(port), "-u", user, "--protocol=tcp", "-e", "SELECT VERSION(); SHOW DATABASES; SHOW TABLES;"]
    if password:
        cmd.insert(5, f"-p{password}")
    proc = subprocess.run(cmd, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=10)
    return {"available": True, "status": "passed" if proc.returncode == 0 else "failed", "returncode": proc.returncode, "output_tail": proc.stdout[-2000:]}


def run_pymysql(host: str, port: int, user: str, password: str) -> dict:
    if not python_module_available("pymysql"):
        return {"available": False, "status": "skipped", "detail": "pymysql unavailable"}
    code = """
import json, pymysql, sys
host, port, user, password = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
conn = pymysql.connect(host=host, port=port, user=user, password=password, database='prismdb', connect_timeout=5)
try:
    cur = conn.cursor()
    cur.execute('SELECT VERSION()')
    version = cur.fetchall()
    cur.execute('SHOW DATABASES')
    dbs = cur.fetchall()
    cur.execute('SHOW TABLES')
    tables = cur.fetchall()
    print(json.dumps({'version': version, 'databases': dbs, 'tables': tables}, default=str))
finally:
    conn.close()
"""
    proc = subprocess.run([sys.executable, "-c", code, host, str(port), user, password], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=10)
    return {"available": True, "status": "passed" if proc.returncode == 0 else "failed", "returncode": proc.returncode, "output_tail": proc.stdout[-2000:]}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=3307)
    ap.add_argument("--user", default="root")
    ap.add_argument("--password", default=os.getenv("PRISMDB_MYSQL_PASSWORD", ""))
    ap.add_argument("--run-live", action="store_true", help="Run live checks for installed CLI/PyMySQL clients.")
    ap.add_argument("--require-real", action="store_true", help="Fail if required real external clients are missing/failing.")
    ap.add_argument("--json-out", default=str(REPORTS / "mysql-external-client-matrix-v62.json"))
    ap.add_argument("--md-out", default=str(REPORTS / "mysql-external-client-matrix-v62.md"))
    args = ap.parse_args()
    REPORTS.mkdir(parents=True, exist_ok=True)

    rows = [detect(c) for c in CLIENTS]
    live = {}
    if args.run_live:
        live["mysql_cli"] = run_mysql_cli(args.host, args.port, args.user, args.password)
        live["python_pymysql"] = run_pymysql(args.host, args.port, args.user, args.password)

    required_ids = {"mysql_cli", "python_pymysql"} if args.require_real else set()
    failures = []
    for row in rows:
        if row["id"] in required_ids and not row["available"]:
            failures.append(f"{row['id']} unavailable")
    for cid, result in live.items():
        if result.get("status") == "failed" or (args.require_real and result.get("status") == "skipped"):
            failures.append(f"{cid} live {result.get('status')}")

    report = {
        "ok": not failures,
        "version": "v62",
        "generated_at_unix": int(time.time()),
        "mode": "required-real" if args.require_real else "detect-only-compatible",
        "host": args.host,
        "port": args.port,
        "clients": rows,
        "live": live,
        "failures": failures,
        "truth_note": "This matrix detects and optionally runs real external clients. In CI without MySQL tools installed, missing clients are marked skipped unless --require-real is used.",
    }
    pathlib.Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    md = ["# MySQL External Client Matrix v62", "", f"Status: {'PASS' if report['ok'] else 'FAIL'}", "", "| Client | Status | Detail |", "|---|---:|---|"]
    for row in rows:
        md.append(f"| {row['name']} | {row['status']} | {row['detail']} |")
    if live:
        md += ["", "## Live checks", ""]
        for cid, result in live.items():
            md.append(f"- `{cid}`: {result.get('status')} — {result.get('detail','')}")
    md += ["", "## Truth note", "", report["truth_note"]]
    pathlib.Path(args.md_out).write_text("\n".join(md) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1

if __name__ == "__main__":
    raise SystemExit(main())
