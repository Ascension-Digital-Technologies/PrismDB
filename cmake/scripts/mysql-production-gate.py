#!/usr/bin/env python3
"""PrismDB v62 MySQL production-candidate gate."""
from __future__ import annotations
import argparse, json, pathlib, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"

CHECKS = [
    ("strict_compat_score", [sys.executable, str(ROOT / "cmake/scripts/mysql-strict-compat-score.py")]),
    ("external_client_matrix", [sys.executable, str(ROOT / "cmake/scripts/mysql-external-client-matrix.py")]),
    ("migration_gate", [sys.executable, str(ROOT / "cmake/scripts/mysql-migration-gate.py")]),
    ("protocol_source_v62", [sys.executable, str(ROOT / "tests/mysql_protocol/mysql_client_compat_v62.py"), "--source-root", str(ROOT), "--json-out", str(REPORTS / "mysql-client-compat-v62.json")]),
]

REQUIRED_FILES = [
    "data/config/mysql.toml",
    "docs/MYSQL-PRODUCTION-CANDIDATE-v62.md",
    "cmake/scripts/mysql-external-client-matrix.py",
    "cmake/scripts/mysql-strict-compat-score.py",
    "cmake/scripts/mysql-migration-gate.py",
    "tests/mysql_protocol/mysql_client_compat_v62.py",
]


def run_check(name: str, cmd: list[str]) -> dict:
    proc = subprocess.run(cmd, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=45)
    return {"name": name, "ok": proc.returncode == 0, "returncode": proc.returncode, "output_tail": proc.stdout[-2500:]}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--run-live", action="store_true", help="Also request external client live checks when available.")
    ap.add_argument("--require-real-external", action="store_true", help="Fail when real external clients are unavailable/failing.")
    ap.add_argument("--json-out", default=str(REPORTS / "mysql-production-gate-v62.json"))
    ap.add_argument("--md-out", default=str(REPORTS / "mysql-production-gate-v62.md"))
    args = ap.parse_args()
    REPORTS.mkdir(parents=True, exist_ok=True)
    checks = []
    missing = [p for p in REQUIRED_FILES if not (ROOT / p).exists()]
    checks.append({"name": "required_files", "ok": not missing, "missing": missing})
    for name, cmd in CHECKS:
        run_cmd = cmd[:]
        if name == "external_client_matrix":
            if args.run_live:
                run_cmd.append("--run-live")
            if args.require_real_external:
                run_cmd.append("--require-real")
        checks.append(run_check(name, run_cmd))
    ok = all(c.get("ok") for c in checks)
    report = {
        "ok": ok,
        "version": "v62",
        "generated_at_unix": int(time.time()),
        "checks": checks,
        "truth_note": "v62 is a MySQL production-candidate gate. It enforces internal protocol/scoring/migration coverage and detects external clients. Use --require-real-external on a machine with mysql/DBeaver/drivers installed for hard external parity gating.",
    }
    pathlib.Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    md = ["# MySQL Production Gate v62", "", f"Status: {'PASS' if ok else 'FAIL'}", ""]
    for c in checks:
        md.append(f"- {'PASS' if c.get('ok') else 'FAIL'} `{c['name']}`")
    md += ["", "## Truth note", "", report["truth_note"]]
    pathlib.Path(args.md_out).write_text("\n".join(md) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if ok else 1

if __name__ == "__main__":
    raise SystemExit(main())
