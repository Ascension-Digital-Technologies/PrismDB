#!/usr/bin/env python3
"""PrismDB v62 MySQL import/export migration gate."""
from __future__ import annotations
import argparse, json, pathlib, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"
FIXTURE = ROOT / "data" / "examples" / "mysql-migration-v62.sql"
TOOL = ROOT / "bin" / ("prismdb-mysql-tool.exe" if sys.platform == "win32" else "prismdb-mysql-tool")


def run(cmd: list[str]) -> dict:
    proc = subprocess.run(cmd, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=20)
    return {"cmd": [str(c) for c in cmd], "returncode": proc.returncode, "ok": proc.returncode == 0, "output_tail": proc.stdout[-2000:]}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--json-out", default=str(REPORTS / "mysql-migration-gate-v62.json"))
    ap.add_argument("--md-out", default=str(REPORTS / "mysql-migration-gate-v62.md"))
    args = ap.parse_args()
    REPORTS.mkdir(parents=True, exist_ok=True)
    checks = []
    checks.append({"name": "tool_exists", "ok": TOOL.exists(), "path": str(TOOL.relative_to(ROOT)) if TOOL.exists() else str(TOOL)})
    checks.append({"name": "fixture_exists", "ok": FIXTURE.exists(), "path": str(FIXTURE.relative_to(ROOT))})
    if TOOL.exists():
        checks.append({"name": "import_dry_run", **run([str(TOOL), "import", "--input", str(FIXTURE), "--database", "app", "--format", "sql", "--dry-run"])})
        checks.append({"name": "export_sql_schema", **run([str(TOOL), "export", "--output", str(REPORTS / "mysql-export-v62-schema.sql"), "--database", "app", "--schema-only", "--format", "sql", "--dry-run"])})
        checks.append({"name": "export_json_data", **run([str(TOOL), "export", "--output", str(REPORTS / "mysql-export-v62-data.json"), "--database", "app", "--data-only", "--format", "json", "--dry-run"])})
        checks.append({"name": "export_csv_table", **run([str(TOOL), "export", "--output", str(REPORTS / "mysql-export-v62-users.csv"), "--database", "app", "--table", "users", "--format", "csv", "--dry-run"])})
    ok = all(c.get("ok") for c in checks)
    report = {"ok": ok, "version": "v62", "generated_at_unix": int(time.time()), "checks": checks, "fixture": str(FIXTURE.relative_to(ROOT)), "truth_note": "This gate verifies PrismDB MySQL migration command paths and dry-run formats. Full migration proof requires importing a real MySQL dump and comparing row/schema hashes."}
    pathlib.Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    md = ["# MySQL Migration Gate v62", "", f"Status: {'PASS' if ok else 'FAIL'}", ""]
    for c in checks:
        md.append(f"- {'PASS' if c.get('ok') else 'FAIL'} `{c['name']}`")
    md += ["", "## Truth note", "", report["truth_note"]]
    pathlib.Path(args.md_out).write_text("\n".join(md) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if ok else 1

if __name__ == "__main__":
    raise SystemExit(main())
