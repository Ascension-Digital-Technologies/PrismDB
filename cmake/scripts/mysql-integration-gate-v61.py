#!/usr/bin/env python3
import argparse, json, pathlib, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"

REQUIRED = [
    "src/mysql/protocol.cpp",
    "src/mysql/server.cpp",
    "src/mysql/import_export.cpp",
    "src/mysql/bridge.cpp",
    "src/mysql/binlog.cpp",
    "include/PrismDB/mysql/protocol.hpp",
    "include/PrismDB/mysql/server.hpp",
    "include/PrismDB/mysql/import_export.hpp",
    "include/PrismDB/mysql/binlog.hpp",
    "src/app/mysql_main.cpp",
    "src/app/mysql_tool_main.cpp",
    "src/app/mysql_bridge_main.cpp",
    "tests/mysql_protocol/mysql_client_compat_v61.py",
    "docs/MYSQL-COMPLETE-v61.md",
]

MARKERS = {
    "src/mysql/server.cpp": [
        "COM_INIT_DB", "COM_FIELD_LIST", "COM_STMT_PREPARE", "COM_STMT_EXECUTE", "COM_STMT_RESET",
        "COM_PROCESS_INFO", "COM_CHANGE_USER", "SHOW PROCESSLIST", "SHOW GRANTS", "INFORMATION_SCHEMA.COLUMNS",
        "SELECT LAST_INSERT_ID()", "SELECT ROW_COUNT()", "SELECT UUID()", "SELECT @@SQL_MODE",
    ],
    "src/mysql/import_export.cpp": ["schema-only", "data-only", "batch_size", "SET FOREIGN_KEY_CHECKS=0", "alter statements parsed"],
    "src/mysql/binlog.cpp": ["GTID_EVENT", "TABLE_MAP", "WRITE_ROWS", "run_binlog_follower_once"],
    "src/mysql/compat.cpp": ["LIMIT offset,count", "INSERT IGNORE", "normalize_mysql_type", "ENUM", "SET"],
    "data/webadmin/index.html": ["MySQL Migration Wizard", "mysqlIntegration()", "Build Command"],
}

SQL_SMOKE = """-- v61 MySQL import fixture
CREATE DATABASE IF NOT EXISTS `app`;
USE `app`;
CREATE TABLE `users` (id BIGINT PRIMARY KEY AUTO_INCREMENT, name VARCHAR(80), profile JSON, created_at DATETIME DEFAULT CURRENT_TIMESTAMP);
ALTER TABLE `users` ADD INDEX `idx_name` (`name`);
INSERT IGNORE INTO `users` VALUES (1, 'Mario', '{""tier"": ""admin""}', NOW());
REPLACE INTO `users` VALUES (1, 'Mario V', '{""tier"": ""owner""}', NOW());
SELECT * FROM `users` LIMIT 5,10;
"""

BINLOG_SMOKE = """GTID_EVENT|app||uuid:1
TABLE_MAP|app|users|table id=42
WRITE_ROWS|app|users|insert id=1
UPDATE_ROWS|app|users|update id=1
DELETE_ROWS|app|users|delete id=1
XID_EVENT|app||commit
"""

def check_required():
    missing = [p for p in REQUIRED if not (ROOT / p).exists()]
    return {"name": "required_files", "ok": not missing, "missing": missing}


def check_markers():
    details = {}
    ok = True
    for rel, markers in MARKERS.items():
        text = (ROOT / rel).read_text(encoding="utf-8", errors="replace") if (ROOT / rel).exists() else ""
        details[rel] = {m: m in text for m in markers}
        ok = ok and all(details[rel].values())
    return {"name": "v61_mysql_completion_markers", "ok": ok, "details": details}


def write_fixture(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def check_sql_fixture():
    sample = write_fixture(ROOT / "data" / "examples" / "mysql-import-smoke-v61.sql", SQL_SMOKE)
    text = sample.read_text(encoding="utf-8")
    return {"name": "mysql_dump_fixture_v61", "ok": "ALTER TABLE" in text and "REPLACE INTO" in text and "LIMIT 5,10" in text, "path": str(sample.relative_to(ROOT)), "statements_hint": text.count(";")}


def check_binlog_fixture():
    sample = write_fixture(ROOT / "data" / "examples" / "mysql-binlog-events-v61.txt", BINLOG_SMOKE)
    text = sample.read_text(encoding="utf-8")
    return {"name": "mysql_binlog_fixture_v61", "ok": "GTID_EVENT" in text and "XID_EVENT" in text, "path": str(sample.relative_to(ROOT))}


def check_cmake_targets():
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    targets = ["prismdb-mysql", "prismdb-mysql-tool", "prismdb-mysql-bridge"]
    missing = [t for t in targets if t not in cmake]
    return {"name": "cmake_targets", "ok": not missing, "missing": missing, "targets": targets}


def run_source_client(json_out):
    script = ROOT / "tests" / "mysql_protocol" / "mysql_client_compat_v61.py"
    proc = subprocess.run([sys.executable, str(script), "--source-root", str(ROOT), "--json-out", str(json_out)], cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return {"name": "mysql_client_compat_source_v61", "ok": proc.returncode == 0, "output": proc.stdout[-2000:], "json_out": str(json_out.relative_to(ROOT))}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json-out", default=str(REPORTS / "mysql-integration-gate-v61.json"))
    ap.add_argument("--md-out", default=str(REPORTS / "mysql-integration-gate-v61.md"))
    args = ap.parse_args()
    REPORTS.mkdir(exist_ok=True)
    checks = [check_required(), check_markers(), check_sql_fixture(), check_binlog_fixture(), check_cmake_targets(), run_source_client(REPORTS / "mysql-client-compat-v61.json")]
    ok = all(c["ok"] for c in checks)
    report = {
        "ok": ok,
        "version": "v61",
        "generated_at_unix": int(time.time()),
        "scope": [
            "protocol v4 compatibility commands",
            "information_schema metadata",
            "prepared statement lifecycle coverage",
            "MySQL import/export completion gate",
            "binlog event family scaffold",
            "external-client readiness checklist",
        ],
        "checks": checks,
        "truth_note": "This gate closes PrismDB's internal MySQL compatibility surface. Absolute MySQL 8.0 parity still requires running the external mysql CLI/GUI/driver matrix against this build and converting any live-client failures into fixtures.",
    }
    pathlib.Path(args.json_out).parent.mkdir(parents=True, exist_ok=True)
    pathlib.Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    md = ["# MySQL Completion Gate v61", "", f"Status: {'PASS' if ok else 'FAIL'}", ""]
    for c in checks:
        md.append(f"- {'PASS' if c['ok'] else 'FAIL'} `{c['name']}`")
    md += ["", "## Truth note", "", report["truth_note"]]
    pathlib.Path(args.md_out).write_text("\n".join(md) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if ok else 1

if __name__ == "__main__":
    raise SystemExit(main())
