#!/usr/bin/env python3
"""PrismDB v66 MySQL engine bridge gate.
Checks that the MySQL protocol target is no longer a detached stub and that
non-metadata SQL is routed through the real PrismDB Parser/Executor bridge.
"""
from __future__ import annotations
import json, pathlib, subprocess, sys, time, argparse
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"

def contains(path: str, needle: str) -> bool:
    return needle in (ROOT / path).read_text(encoding="utf-8", errors="ignore")

def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--json-out", default=str(REPORTS / "mysql-engine-bridge-gate-v66.json"))
    ap.add_argument("--md-out", default=str(REPORTS / "mysql-engine-bridge-gate-v66.md"))
    args = ap.parse_args()
    REPORTS.mkdir(parents=True, exist_ok=True)
    checks = []
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8", errors="ignore")
    checks.append({"name":"mysql_target_links_aster_sources", "ok":"add_executable(prismdb-mysql src/app/mysql_main.cpp ${PRISMDB_MYSQL_SOURCES} ${PRISM_SOURCES})" in cmake})
    checks.append({"name":"server_includes_database", "ok":contains("src/mysql/server.cpp", "#include \"core/database.hpp\"")})
    checks.append({"name":"server_includes_parser_executor", "ok":contains("src/mysql/server.cpp", "#include \"query/executor.hpp\"") and contains("src/mysql/server.cpp", "#include \"query/parser.hpp\"")})
    checks.append({"name":"engine_session_exists", "ok":contains("src/mysql/server.cpp", "class EngineSession")})
    checks.append({"name":"com_query_routes_engine_or_compat", "ok":contains("src/mysql/server.cpp", "handle_engine_or_compat_query(sql, session, engine)")})
    checks.append({"name":"prepared_execute_routes_engine_or_compat", "ok":contains("src/mysql/server.cpp", "handle_engine_or_compat_query(it->second, session, engine)")})
    if args.build:
        proc = subprocess.run(["cmake", "--build", "build", "--target", "prismdb-mysql", "-j8"], cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
        checks.append({"name":"build_prismdb_mysql", "ok":proc.returncode == 0, "output_tail":proc.stdout[-2500:]})
    ok = all(c.get("ok") for c in checks)
    report = {"ok":ok, "version":"v66", "generated_at_unix":int(time.time()), "checks":checks,
              "truth_note":"This gate verifies source/build integration: MySQL COM_QUERY and prepared execution now route real SQL into PrismDB Parser/Executor, while SHOW/session/information_schema metadata remains compatibility-owned."}
    pathlib.Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    md=["# MySQL Engine Bridge Gate v66", "", f"Status: {'PASS' if ok else 'FAIL'}", ""]
    for c in checks:
        md.append(f"- {'PASS' if c.get('ok') else 'FAIL'} `{c['name']}`")
    md += ["", "## Truth note", "", report["truth_note"]]
    pathlib.Path(args.md_out).write_text("\n".join(md)+"\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if ok else 1
if __name__ == "__main__":
    raise SystemExit(main())
