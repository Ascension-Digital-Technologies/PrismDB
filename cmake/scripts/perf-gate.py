#!/usr/bin/env python3
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"
REPORTS.mkdir(exist_ok=True)

CASE_RE = re.compile(r"^case=(?P<name>\S+).*?ops_per_sec=(?P<ops>[0-9.]+).*?rows_per_sec=(?P<rows>[0-9.]+)")

def find_binary():
    names = ["prismdb_perf_foundation", "prismdb_perf_foundation.exe"]
    for name in names:
        for path in [ROOT / "bin" / name, ROOT / "build" / name, ROOT / "build" / "bin" / name]:
            if path.exists():
                return path
    return None

def run(cmd, **kwargs):
    print("+", " ".join(map(str, cmd)))
    return subprocess.run(cmd, cwd=ROOT, text=True, capture_output=True, **kwargs)

def configure_and_build():
    build = ROOT / "build" / "perf-v65"
    build.mkdir(parents=True, exist_ok=True)
    cmake = shutil.which("cmake")
    if not cmake:
        return False, "cmake not found"
    gen = run([cmake, "-S", str(ROOT), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release"])
    if gen.returncode != 0:
        return False, gen.stdout + gen.stderr
    b = run([cmake, "--build", str(build), "--target", "prismdb_perf_foundation", "--config", "Release"], timeout=180)
    if b.returncode != 0:
        return False, b.stdout + b.stderr
    return True, gen.stdout + b.stdout

def parse_cases(output):
    cases = {}
    for line in output.splitlines():
        m = CASE_RE.match(line.strip())
        if m:
            cases[m.group("name")] = {
                "ops_per_second": float(m.group("ops")),
                "rows_per_second": float(m.group("rows")),
            }
    return cases

def main():
    ap = argparse.ArgumentParser(description="PrismDB v65 performance gate")
    ap.add_argument("--build", action="store_true", help="configure and build prismdb_perf_foundation first")
    ap.add_argument("--rows", type=int, default=1000)
    ap.add_argument("--point-iterations", type=int, default=250)
    ap.add_argument("--update-iterations", type=int, default=25)
    ap.add_argument("--report-only", action="store_true", help="generate report even if benchmark binary is absent")
    ns = ap.parse_args()

    build_log = ""
    if ns.build:
        ok, build_log = configure_and_build()
        if not ok and not ns.report_only:
            print(build_log)
            return 2

    binary = find_binary()
    benchmark_output = ""
    status = "not_run"
    cases = {}
    if binary:
        json_out = REPORTS / "perf-foundation-v65.json"
        proc = run([str(binary), "--rows", str(ns.rows), "--point-iterations", str(ns.point_iterations), "--update-iterations", str(ns.update_iterations), "--json-out", str(json_out)], timeout=120)
        benchmark_output = proc.stdout + proc.stderr
        status = "pass" if proc.returncode == 0 else "fail"
        cases = parse_cases(benchmark_output)
        if proc.returncode != 0 and not ns.report_only:
            print(benchmark_output)
            return proc.returncode
    elif not ns.report_only:
        print("prismdb_perf_foundation binary not found; run with --build or build the target first")
        return 2

    summary = {
        "version": "v65",
        "status": status if cases or status == "fail" else "report_only",
        "benchmark_binary": str(binary) if binary else None,
        "cases": cases,
        "notes": [
            "Use this gate to track primary-key fast path, plan cache, prepared cache, and MySQL packet encoder performance.",
            "Future gates should fail if primary_key_point_lookup_fast, plan_cache_repeated_lookup, prepared_statement_cache_lookup, or mysql_fast_resultset_encode regress beyond threshold."
        ]
    }
    (REPORTS / "perf-gate-v65.json").write_text(json.dumps(summary, indent=2) + "\n")
    md = ["# PrismDB v65 Performance Gate", "", f"Status: **{summary['status']}**", ""]
    if binary:
        md.append(f"Benchmark binary: `{binary}`")
    else:
        md.append("Benchmark binary: not found; report-only mode used.")
    md += ["", "## Cases", "", "| Case | Ops/sec | Rows/sec |", "|---|---:|---:|"]
    for name, c in cases.items():
        md.append(f"| `{name}` | {c['ops_per_second']:.2f} | {c['rows_per_second']:.2f} |")
    if not cases:
        md.append("| not run | 0 | 0 |")
    md += ["", "## Build log excerpt", "", "```", (build_log or benchmark_output or "No build output captured.")[-4000:], "```", ""]
    (REPORTS / "perf-gate-v65.md").write_text("\n".join(md))
    print(f"performance_gate={summary['status']}")
    print(f"report={REPORTS / 'perf-gate-v65.md'}")
    return 0 if summary['status'] in {"pass", "report_only", "not_run"} else 1

if __name__ == "__main__":
    raise SystemExit(main())
