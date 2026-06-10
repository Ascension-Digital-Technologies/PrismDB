#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import subprocess
import time
import xml.etree.ElementTree as ET
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Iterable

VERSION = "v52"

@dataclass(frozen=True)
class Case:
    id: str
    area: str
    feature: str
    sql: str
    expected: str
    priority: str
    status: str
    mode: str
    notes: str
    mysql_reference: str
    prismdb_target: str

CASES: list[Case] = [
    Case("sql-select-basic", "Basic SQL", "SELECT projection", "SELECT 1 AS one;", "one row, one column named one", "P0", "supported", "runnable", "Core projection support.", "SELECT expressions and aliases", "keep stable"),
    Case("sql-create-insert-select", "Basic SQL", "CREATE/INSERT/SELECT", "CREATE TABLE users (id INT, name TEXT); INSERT INTO users VALUES (1, 'mario'); SELECT * FROM users;", "row returned with id/name", "P0", "supported", "runnable", "Core table lifecycle.", "basic table lifecycle", "keep stable"),
    Case("sql-update-delete", "Basic SQL", "UPDATE/DELETE", "CREATE TABLE upd (id INT, name TEXT); INSERT INTO upd VALUES (1, 'mario'); UPDATE upd SET name='neo' WHERE id=1; DELETE FROM upd WHERE id=1; SELECT * FROM upd;", "empty result after delete", "P0", "supported", "runnable", "Mutation smoke case with setup.", "DML with WHERE", "keep stable"),
    Case("sql-alter-add", "DDL", "ALTER ADD COLUMN", "CREATE TABLE alter_add (id INT); ALTER TABLE alter_add ADD COLUMN email TEXT;", "schema includes email", "P0", "supported", "runnable", "Already part of SQL hardening path.", "ALTER TABLE ADD COLUMN", "keep stable"),
    Case("sql-alter-rename", "DDL", "ALTER RENAME COLUMN/TABLE", "CREATE TABLE alter_rename (id INT); ALTER TABLE alter_rename RENAME TO alter_renamed;", "table renamed", "P1", "foundation", "runnable", "Supported paths need wider rollback tests.", "ALTER TABLE RENAME", "complete rollback matrix"),
    Case("sql-alter-drop", "DDL", "ALTER DROP COLUMN", "CREATE TABLE alter_drop (id INT, email TEXT); ALTER TABLE alter_drop DROP COLUMN email;", "schema rebuild succeeds", "P1", "foundation", "runnable", "Needs stronger rebuild and rollback matrix.", "ALTER TABLE DROP COLUMN", "atomic rebuild journal"),
    Case("sql-expr-functions", "Expressions", "COALESCE/NULLIF/CAST/CASE", "CREATE TABLE expr (id INT, name TEXT); INSERT INTO expr VALUES (1, NULL); SELECT CASE WHEN id = 1 THEN COALESCE(name, 'none') ELSE CAST(id AS TEXT) END AS label FROM expr;", "computed label none", "P0", "supported", "runnable", "v28/v29 expression work.", "built-in scalar expressions", "expanded in v52; add collation/date typing next"),
    Case("sql-string-functions", "Expressions", "LOWER/UPPER/LENGTH/CONCAT/SUBSTRING", "CREATE TABLE strfn (id INT, name TEXT); INSERT INTO strfn VALUES (1, 'Mario'); SELECT LOWER(name) AS lower_name, UPPER(name) AS upper_name, LENGTH(name) AS len, CONCAT(name, '-db') AS label, SUBSTRING(name, 2, 3) AS mid FROM strfn;", "string function projections match MySQL-style behavior", "P0", "supported", "runnable", "v52 adds common MySQL string scalar functions.", "LOWER, UPPER, LENGTH, CONCAT, SUBSTRING", "keep stable and add collation rules"),
    Case("sql-numeric-functions", "Expressions", "ABS/ROUND/CEIL/FLOOR", "CREATE TABLE numfn (id INT, amount DOUBLE); INSERT INTO numfn VALUES (1, -12.75); SELECT ABS(amount) AS abs_amount, ROUND(amount, 1) AS rounded, CEIL(amount) AS ceil_amount, FLOOR(amount) AS floor_amount FROM numfn;", "numeric scalar functions return MySQL-style values", "P0", "supported", "runnable", "v52 adds common numeric scalar functions.", "ABS, ROUND, CEIL, FLOOR", "add more math functions"),
    Case("sql-date-functions", "Expressions", "NOW/CURDATE/CURTIME", "CREATE TABLE dtfn (id INT); INSERT INTO dtfn VALUES (1); SELECT NOW() AS now_value, CURDATE() AS date_value, CURTIME() AS time_value FROM dtfn;", "date/time scalar functions return formatted strings", "P1", "foundation", "runnable", "v52 adds local server-time scalar functions; typed date storage remains future work.", "NOW, CURRENT_TIMESTAMP, CURDATE, CURTIME", "add typed date/time values"),
    Case("sql-set-ops", "Set operations", "UNION/INTERSECT/EXCEPT", "SELECT 1 AS id UNION SELECT 1 AS id; SELECT 1 AS id UNION ALL SELECT 1 AS id;", "UNION dedups; UNION ALL keeps duplicates", "P1", "supported", "runnable", "Needs more duplicate/null edge tests.", "set operations", "add null/type matrix"),
    Case("sql-window-basic", "Window functions", "ROW_NUMBER/RANK/DENSE_RANK", "CREATE TABLE win (id INT); INSERT INTO win VALUES (1); INSERT INTO win VALUES (2); SELECT id, ROW_NUMBER() OVER (ORDER BY id) AS rn FROM win;", "ordered row numbers", "P1", "foundation", "runnable", "Basic support exists; frame semantics need expansion.", "basic window functions", "frame semantics"),
    Case("sql-window-lag-lead", "Window functions", "LAG/LEAD", "CREATE TABLE laglead (id INT); INSERT INTO laglead VALUES (1); INSERT INTO laglead VALUES (2); SELECT id, LAG(id) OVER (ORDER BY id) AS prev_id, LEAD(id) OVER (ORDER BY id) AS next_id FROM laglead;", "previous/next values", "P1", "foundation", "runnable", "Needs broad partition/frame tests.", "LAG/LEAD", "partition/frame tests"),
    Case("sql-subquery-where", "Subqueries", "WHERE IN subquery", "SELECT * FROM accounts WHERE id IN (SELECT id FROM accounts);", "filtered result", "P0", "planned", "blocked", "Major MySQL compatibility gap.", "WHERE IN subquery", "implement subquery planner"),
    Case("sql-subquery-exists", "Subqueries", "WHERE EXISTS subquery", "SELECT * FROM accounts a WHERE EXISTS (SELECT 1 FROM accounts b WHERE b.id=a.id);", "semi-join style filter", "P0", "planned", "blocked", "Common ORM query shape.", "EXISTS correlated subquery", "implement correlated subquery support"),
    Case("sql-subquery-derived", "Subqueries", "Derived table", "SELECT * FROM (SELECT id FROM accounts) AS t;", "derived result", "P1", "planned", "blocked", "Needed for application compatibility.", "derived tables", "implement FROM subquery"),
    Case("sql-join-inner", "Joins", "INNER JOIN", "SELECT * FROM accounts a JOIN accounts b ON a.id=b.id;", "joined result", "P0", "supported", "blocked", "Requires seeded accounts table in integration harness.", "inner joins", "add fixture-aware runner"),
    Case("sql-join-left", "Joins", "LEFT JOIN", "SELECT * FROM accounts a LEFT JOIN accounts b ON a.id=b.id;", "outer join result", "P0", "planned", "blocked", "Outer join semantics are a MySQL parity requirement.", "LEFT JOIN", "implement outer joins"),
    Case("optimizer-stats", "Optimizer", "ANALYZE/statistics", "ANALYZE accounts; EXPLAIN SELECT * FROM accounts WHERE id=1;", "estimated rows/cost", "P0", "foundation", "blocked", "Stats-aware planner exists; histograms remain.", "optimizer stats", "histograms/selectivity"),
    Case("optimizer-multijoin", "Optimizer", "multi-join costing", "EXPLAIN SELECT * FROM accounts a JOIN accounts b ON a.id=b.id JOIN accounts c ON b.id=c.id;", "costed join order", "P0", "foundation", "blocked", "Needs deeper N-way join enumeration.", "join optimizer", "N-way enumeration"),
    Case("index-composite", "Indexes", "composite indexes", "CREATE INDEX idx_accounts_id_name ON accounts (id, name);", "index created and planned", "P0", "planned", "blocked", "Important MySQL/InnoDB parity gap.", "multi-column indexes", "composite index planner/executor"),
    Case("index-covering", "Indexes", "covering index scans", "EXPLAIN SELECT id FROM accounts WHERE id=1;", "index-only plan", "P1", "foundation", "blocked", "Recognition exists; needs execution/coverage tests.", "covering indexes", "execution verification"),
    Case("tx-isolation", "Transactions/MVCC", "isolation matrix", "BEGIN; SELECT * FROM accounts; COMMIT;", "isolation invariant", "P0", "foundation", "blocked", "Needs multi-connection harness.", "transaction isolation", "multi-session harness"),
    Case("tx-deadlock", "Transactions/MVCC", "deadlock detection", "-- two-session lock wait/deadlock scenario", "deadlock victim selected", "P0", "foundation", "planned", "Diagnostics exist; stress harness needed.", "deadlock detector", "stress harness"),
    Case("repl-snapshot-wal", "Replication", "snapshot + WAL replica sync", "-- create snapshot, stream WAL, verify replica root", "replica catches up", "P0", "foundation", "planned", "Needs automated promotion/failover drill.", "replication sync", "promotion drill"),
    Case("backup-pitr", "Backup/PITR", "restore matrix", "-- backup, mutate, PITR restore, verify result", "restored state matches target", "P0", "foundation", "planned", "Needs matrix script with corrupt/missing manifest cases.", "PITR", "restore matrix"),
]

WEIGHTS = {"supported": 1.0, "foundation": 0.55, "planned": 0.0}


def score(cases: Iterable[Case]) -> dict[str, object]:
    by_area: dict[str, list[Case]] = {}
    for case in cases:
        by_area.setdefault(case.area, []).append(case)
    areas = []
    total_weight = 0.0
    total = 0
    for area, items in sorted(by_area.items()):
        pct = round(100 * sum(WEIGHTS[i.status] for i in items) / len(items))
        runnable = sum(1 for i in items if i.mode == "runnable")
        blocked = sum(1 for i in items if i.mode == "blocked")
        planned = sum(1 for i in items if i.mode == "planned")
        areas.append({"area": area, "percent": pct, "cases": len(items), "runnable": runnable, "blocked": blocked, "planned": planned})
        total_weight += sum(WEIGHTS[i.status] for i in items)
        total += len(items)
    return {"overall_percent": round(100 * total_weight / max(total, 1)), "areas": areas}


def suite_payload() -> dict[str, object]:
    return {
        "ok": True,
        "suite": f"mysql-compat-suite-{VERSION}",
        "target": "practical MySQL-style application compatibility",
        "score": score(CASES),
        "cases": [asdict(c) for c in CASES],
        "recommended_order": [
            "expand scalar function parity and type coercion edge cases",
            "implement subquery planner: WHERE IN, EXISTS, and derived tables",
            "add LEFT JOIN and outer-join null-extension semantics",
            "finish composite index planner/executor support",
            "add histograms and N-way join costing",
            "build fixture-aware multi-session deadlock/isolation harness",
            "automate replication snapshot+WAL promotion drill",
            "complete backup/PITR restore matrix",
        ],
    }


def write_junit(root: Path, results: list[dict[str, object]]) -> None:
    testsuite = ET.Element("testsuite", name="prismdb-mysql-compat", tests=str(len(results)))
    failures = 0
    skipped = 0
    for r in results:
        tc = ET.SubElement(testsuite, "testcase", classname=str(r["area"]), name=str(r["id"]), time=str(r.get("seconds", 0)))
        if r["outcome"] == "skipped":
            skipped += 1
            ET.SubElement(tc, "skipped", message=str(r.get("reason", "not runnable")))
        elif r["outcome"] == "failed":
            failures += 1
            fail = ET.SubElement(tc, "failure", message=str(r.get("reason", "failed")))
            fail.text = str(r.get("stderr", ""))[:4000]
    testsuite.set("failures", str(failures))
    testsuite.set("skipped", str(skipped))
    tree = ET.ElementTree(testsuite)
    ET.indent(tree, space="  ")
    tree.write(root / "reports" / "mysql-compat-suite-v52.junit.xml", encoding="utf-8", xml_declaration=True)


def write_reports(root: Path, run_results: list[dict[str, object]] | None = None) -> None:
    reports = root / "reports"
    reports.mkdir(exist_ok=True)
    examples = root / "examples"
    examples.mkdir(exist_ok=True)
    data = suite_payload()
    if run_results is not None:
        data["run"] = {
            "ok": all(r["outcome"] in {"passed", "skipped"} for r in run_results),
            "cases": run_results,
            "passed": sum(1 for r in run_results if r["outcome"] == "passed"),
            "failed": sum(1 for r in run_results if r["outcome"] == "failed"),
            "skipped": sum(1 for r in run_results if r["outcome"] == "skipped"),
        }
    (reports / "mysql-compat-suite-v52.json").write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    lines = [
        "PrismDB MySQL compatibility suite v52",
        f"overall_percent {data['score']['overall_percent']}",
        "target practical MySQL-style application compatibility",
        "",
        "area_scores",
    ]
    for area in data["score"]["areas"]:
        lines.append(f"- {area['area']}: {area['percent']}% across {area['cases']} case(s), runnable={area['runnable']}, blocked={area['blocked']}, planned={area['planned']}")
    lines.extend(["", "cases"])
    for c in CASES:
        lines.append(f"- {c.id} [{c.priority}] {c.status}/{c.mode}: {c.feature} :: expected={c.expected} :: target={c.prismdb_target}")
    if run_results is not None:
        lines.extend(["", "run_results"])
        for r in run_results:
            lines.append(f"- {r['id']}: {r['outcome']} {r.get('reason','')}")
    lines.extend(["", "recommended_order"] + [f"{i + 1}. {item}" for i, item in enumerate(data["recommended_order"])])
    (reports / "mysql-compat-suite-v52.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    md = ["# PrismDB MySQL Compatibility Suite v52", "", f"Overall readiness: **{data['score']['overall_percent']}%**", "", "## Area scores", "", "| Area | Score | Cases | Runnable | Blocked | Planned |", "|---|---:|---:|---:|---:|---:|"]
    for area in data["score"]["areas"]:
        md.append(f"| {area['area']} | {area['percent']}% | {area['cases']} | {area['runnable']} | {area['blocked']} | {area['planned']} |")
    md += ["", "## Case matrix", "", "| ID | Area | Feature | Priority | Status | Mode | Target |", "|---|---|---|---|---|---|---|"]
    for c in CASES:
        md.append(f"| `{c.id}` | {c.area} | {c.feature} | {c.priority} | {c.status} | {c.mode} | {c.prismdb_target} |")
    md += ["", "## Recommended implementation order"] + [f"{i+1}. {item}" for i, item in enumerate(data["recommended_order"])]
    (reports / "mysql-compat-suite-v52.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    sql_lines = ["-- PrismDB MySQL compatibility suite v52", "-- Runnable cases may be executed individually by scripts/mysql-compat-suite.py --binary <path>.", "-- Blocked/planned cases remain documented until their engine features land.", ""]
    for c in CASES:
        sql_lines.append(f"-- case: {c.id} | {c.area} | {c.status} | {c.mode} | {c.priority}")
        sql_lines.append(f"-- expected: {c.expected}")
        if c.mode == "runnable":
            for stmt in c.sql.split("; "):
                stmt = stmt.strip()
                if stmt:
                    sql_lines.append(stmt if stmt.endswith(";") or stmt.startswith("--") else stmt + ";")
        else:
            sql_lines.append("-- " + c.sql.replace("\n", "\n-- "))
        sql_lines.append("")
    (examples / "mysql-compat-suite-v52.sql").write_text("\n".join(sql_lines), encoding="utf-8")


def run_cases(root: Path, binary: str | None) -> list[dict[str, object]]:
    results: list[dict[str, object]] = []
    if not binary:
        return [{"id": c.id, "area": c.area, "outcome": "skipped", "reason": "no binary supplied", "seconds": 0} for c in CASES]
    exe = Path(binary)
    if not exe.exists():
        return [{"id": c.id, "area": c.area, "outcome": "skipped", "reason": f"binary not found: {exe}", "seconds": 0} for c in CASES]
    tmp = root / "reports" / "mysql-compat-suite-v52-run"
    tmp.mkdir(parents=True, exist_ok=True)
    for c in CASES:
        if c.mode != "runnable":
            results.append({"id": c.id, "area": c.area, "outcome": "skipped", "reason": c.mode, "seconds": 0})
            continue
        sql_path = tmp / f"{c.id}.sql"
        sql_path.write_text(c.sql + "\n", encoding="utf-8")
        started = time.perf_counter()
        try:
            completed = subprocess.run([str(exe), str(sql_path)], cwd=root, text=True, capture_output=True, timeout=30)
            seconds = round(time.perf_counter() - started, 4)
            outcome = "passed" if completed.returncode == 0 else "failed"
            results.append({"id": c.id, "area": c.area, "outcome": outcome, "reason": "" if outcome == "passed" else f"exit {completed.returncode}", "seconds": seconds, "stdout": completed.stdout[-2000:], "stderr": completed.stderr[-2000:]})
        except Exception as exc:
            results.append({"id": c.id, "area": c.area, "outcome": "failed", "reason": str(exc), "seconds": round(time.perf_counter() - started, 4)})
    return results


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate and optionally run PrismDB MySQL compatibility suite reports.")
    parser.add_argument("--root", default=".", help="PrismDB repo root")
    parser.add_argument("--binary", default=None, help="Optional prismdb executable to run runnable SQL cases")
    args = parser.parse_args()
    root = Path(args.root).resolve()
    results = run_cases(root, args.binary) if args.binary else None
    write_reports(root, results)
    if results is not None:
        write_junit(root, results)
    print(root / "reports" / "mysql-compat-suite-v52.txt")
    return 1 if results and any(r["outcome"] == "failed" for r in results) else 0

if __name__ == "__main__":
    raise SystemExit(main())
