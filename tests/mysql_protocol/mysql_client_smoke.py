#!/usr/bin/env python3
import argparse
import json
import pathlib
import sys

REQUIRED = [
    "src/app/mysql_main.cpp",
    "src/mysql/protocol.cpp",
    "src/mysql/compat.cpp",
    "src/mysql/server.cpp",
    "include/PrismDB/mysql/protocol.hpp",
    "include/PrismDB/mysql/compat.hpp",
    "include/PrismDB/mysql/server.hpp",
    "docs/MYSQL-INTEGRATION-v57.md",
    "docs/MYSQL-TYPE-COMPATIBILITY-v57.md",
]


def source_smoke(root: pathlib.Path):
    missing = [p for p in REQUIRED if not (root / p).exists()]
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    checks = {
        "required_files_present": not missing,
        "cmake_target_prismdb_mysql": "add_executable(prismdb-mysql" in cmake,
        "mysql_sources_registered": "PRISMDB_MYSQL_SOURCES" in cmake,
    }
    return checks, missing


def live_smoke(host: str, port: int):
    try:
        import pymysql  # type: ignore
    except Exception as exc:  # pragma: no cover
        return {"live_skipped": True, "reason": f"pymysql unavailable: {exc}"}

    conn = pymysql.connect(host=host, port=port, user="root", password="", database="prismdb", connect_timeout=3)
    try:
        with conn.cursor() as cur:
            cur.execute("SELECT 1")
            select_one = cur.fetchall()
            cur.execute("SHOW DATABASES")
            databases = cur.fetchall()
            cur.execute("SHOW TABLES")
            tables = cur.fetchall()
        return {
            "live_skipped": False,
            "select_one": select_one,
            "databases": databases,
            "tables": tables,
        }
    finally:
        conn.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source-root", default=".")
    ap.add_argument("--live", action="store_true")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=3307)
    ap.add_argument("--json-out")
    args = ap.parse_args()

    root = pathlib.Path(args.source_root).resolve()
    checks, missing = source_smoke(root)
    result = {"checks": checks, "missing": missing, "live": None, "status": "passed"}
    if missing or not all(checks.values()):
        result["status"] = "failed"
    if args.live:
        try:
            result["live"] = live_smoke(args.host, args.port)
        except Exception as exc:
            result["live"] = {"live_failed": True, "error": str(exc)}
            result["status"] = "failed"
    text = json.dumps(result, indent=2, sort_keys=True)
    print(text)
    if args.json_out:
        pathlib.Path(args.json_out).write_text(text + "\n", encoding="utf-8")
    return 0 if result["status"] == "passed" else 1


if __name__ == "__main__":
    sys.exit(main())
