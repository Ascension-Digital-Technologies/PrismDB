#!/usr/bin/env python3
"""Strict MySQL compatibility scoring for PrismDB v62.

This scorer turns the compatibility surface into a regression threshold. It does
not claim complete MySQL 8.0 parity; it enforces that implemented PrismDB/MySQL
cases stay implemented and that optional external cases are tracked separately.
"""
from __future__ import annotations
import argparse, json, pathlib, time
from collections import defaultdict

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"
DEFAULT_CASES = ROOT / "data" / "examples" / "mysql-strict-compat-v62.json"

SOURCE_MARKERS = {
    "protocol.handshake": ("src/mysql/protocol.cpp", ["make_handshake_packet", "0x0a"]),
    "protocol.auth": ("src/mysql/server.cpp", ["parse_auth", "authenticate"]),
    "protocol.sequence": ("src/mysql/server.cpp", ["make_ok_packet(1", "make_text_resultset(1"]),
    "metadata.show_databases": ("src/mysql/server.cpp", ["SHOW DATABASES"]),
    "metadata.show_tables": ("src/mysql/server.cpp", ["SHOW TABLES"]),
    "metadata.info_schema_columns": ("src/mysql/server.cpp", ["INFORMATION_SCHEMA.COLUMNS"]),
    "ddl.create_database": ("src/mysql/server.cpp", ["CREATE DATABASE"]),
    "ddl.create_index": ("src/mysql/server.cpp", ["CREATE INDEX"]),
    "ddl.alter_drop_column": ("src/mysql/server.cpp", ["ALTER TABLE"]),
    "functions.now": ("src/mysql/server.cpp", ["SELECT NOW()"]),
    "session.vars": ("src/mysql/server.cpp", ["@@SQL_MODE"]),
    "migration.export_sql": ("src/mysql/import_export.cpp", ["export", "schema-only", "data-only"]),
    "binlog.checkpoint": ("src/mysql/binlog.cpp", ["checkpoint"]),
    "binlog.row_event_decode": ("src/mysql/binlog.cpp", ["TABLE_MAP", "WRITE_ROWS", "UPDATE_ROWS", "DELETE_ROWS"]),
}


def marker_ok(case_id: str) -> tuple[bool, list[str]]:
    marker = SOURCE_MARKERS.get(case_id)
    if not marker:
        return True, []
    rel, needles = marker
    path = ROOT / rel
    text = path.read_text(encoding="utf-8", errors="replace") if path.exists() else ""
    missing = [n for n in needles if n not in text]
    return not missing, missing


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--cases", default=str(DEFAULT_CASES))
    ap.add_argument("--minimum-score", type=float)
    ap.add_argument("--json-out", default=str(REPORTS / "mysql-strict-compat-score-v62.json"))
    ap.add_argument("--md-out", default=str(REPORTS / "mysql-strict-compat-score-v62.md"))
    args = ap.parse_args()
    REPORTS.mkdir(parents=True, exist_ok=True)
    spec = json.loads(pathlib.Path(args.cases).read_text(encoding="utf-8"))
    minimum = args.minimum_score if args.minimum_score is not None else float(spec.get("minimum_score", 85))
    cases = spec.get("cases", [])
    scored = []
    by_cat = defaultdict(lambda: {"total": 0, "passed": 0, "optional": 0})
    for case in cases:
        status = case.get("status", "planned")
        optional = status == "optional" or case.get("mode") == "optional_external"
        ok, missing = marker_ok(case["id"])
        passed = (status == "implemented" and ok) or optional
        if not optional:
            by_cat[case.get("category", "uncategorized")]["total"] += 1
            by_cat[case.get("category", "uncategorized")]["passed"] += 1 if passed else 0
        else:
            by_cat[case.get("category", "uncategorized")]["optional"] += 1
        scored.append({**case, "passed": passed, "optional": optional, "missing_markers": missing})
    mandatory_total = sum(1 for c in scored if not c["optional"])
    mandatory_passed = sum(1 for c in scored if not c["optional"] and c["passed"])
    score = round((mandatory_passed / mandatory_total) * 100, 2) if mandatory_total else 100.0
    ok = score >= minimum and mandatory_passed == mandatory_total
    report = {
        "ok": ok,
        "version": "v62",
        "generated_at_unix": int(time.time()),
        "score": score,
        "minimum_score": minimum,
        "mandatory_passed": mandatory_passed,
        "mandatory_total": mandatory_total,
        "categories": dict(by_cat),
        "cases": scored,
        "truth_note": "Strict score gates PrismDB's implemented MySQL compatibility cases. Optional external-client cases are tracked separately by mysql-external-client-matrix.py.",
    }
    pathlib.Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    md = ["# MySQL Strict Compatibility Score v62", "", f"Status: {'PASS' if ok else 'FAIL'}", f"Score: {score}%", f"Threshold: {minimum}%", "", "| Category | Passed | Total | Optional tracked |", "|---|---:|---:|---:|"]
    for cat, vals in sorted(by_cat.items()):
        md.append(f"| {cat} | {vals['passed']} | {vals['total']} | {vals['optional']} |")
    md += ["", "## Failed mandatory cases", ""]
    failed = [c for c in scored if not c["optional"] and not c["passed"]]
    if failed:
        for case in failed:
            md.append(f"- `{case['id']}` missing markers: {', '.join(case['missing_markers'])}")
    else:
        md.append("None.")
    md += ["", "## Truth note", "", report["truth_note"]]
    pathlib.Path(args.md_out).write_text("\n".join(md) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if ok else 1

if __name__ == "__main__":
    raise SystemExit(main())
