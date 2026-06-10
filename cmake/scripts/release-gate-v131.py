#!/usr/bin/env python3
"""Run the PrismDB v131 release-candidate validation gate."""
from __future__ import annotations

import json
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"
REPORTS.mkdir(exist_ok=True)
BUILD = ROOT / "build"
CONFIG = "Release"
checks: list[dict[str, object]] = []


def run(name: str, cmd: list[str | pathlib.Path], required: bool = True, timeout: int = 300) -> bool:
    start = time.time()
    ok = False
    out = ""
    try:
        process = subprocess.run(
            [str(part) for part in cmd],
            cwd=ROOT,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=timeout,
        )
        ok = process.returncode == 0
        out = process.stdout[-6000:]
    except Exception as exc:  # pragma: no cover - release tooling guardrail
        out = str(exc)
    checks.append(
        {
            "name": name,
            "ok": ok,
            "required": required,
            "seconds": round(time.time() - start, 3),
            "cmd": [str(part) for part in cmd],
            "output_tail": out,
        }
    )
    print(f"{('PASS' if ok else 'FAIL')} {name} required={required}", flush=True)
    return ok or not required


def bin_path(name: str) -> pathlib.Path:
    suffix = ".exe" if sys.platform.startswith("win") else ""
    return ROOT / "bin" / f"{name}{suffix}"


def main() -> int:
    py = sys.executable

    run("cmake-configure", ["cmake", "-S", ROOT, "-B", BUILD, f"-DCMAKE_BUILD_TYPE={CONFIG}"], True, 240)
    run(
        "cmake-build-release-gate-targets",
        [
            "cmake",
            "--build",
            BUILD,
            "--config",
            CONFIG,
            "--target",
            "prismdb",
            "prismdb_test_suite",
            "prismdb_perf_foundation",
        ],
        True,
        900,
    )

    run("stable-github-package-v127", [py, "cmake/scripts/stable-github-package-v127.py"], False, 120)
    run("windows-installer-verify-v128", [py, "cmake/scripts/windows-installer-verify-v128.py"], True, 120)
    run("linux-service-verify-v129", [py, "cmake/scripts/linux-service-verify-v129.py"], True, 120)
    run("legacy-name-scan-v126", [py, "cmake/scripts/legacy-name-scan-v126.py"], True, 120)
    run("prismdb_tests", [bin_path("prismdb_tests")], True, 240)
    run("prismdb_conformance", [bin_path("prismdb_conformance")], True, 240)
    run("prismdb_perf_foundation", [bin_path("prismdb_perf_foundation")], True, 240)
    run("transaction-visibility-gate-v126", [py, "cmake/scripts/transaction-visibility-gate-v126.py"], True, 180)
    run("soak-recovery-gate-v130-quick", [py, "cmake/scripts/soak-recovery-gate-v130.py", "--quick"], False, 240)
    run("package-release-v131", [py, "cmake/scripts/package-release-v131.py"], True, 180)

    ok = all(bool(c["ok"]) or not bool(c["required"]) for c in checks)
    summary = {"ok": ok, "version": "v131", "checks": checks}
    (REPORTS / "release-gate-v131.json").write_text(json.dumps(summary, indent=2) + "\n")
    (REPORTS / "release-gate-v131.md").write_text(
        "\n".join(
            [
                "# PrismDB v131 Stable Release Candidate Gate",
                "",
                f"Overall: {'PASS' if ok else 'FAIL'}",
                "",
            ]
            + [
                f"- {'PASS' if c['ok'] else 'FAIL'} `{c['name']}` required={c['required']} seconds={c['seconds']}"
                for c in checks
            ]
        )
        + "\n"
    )
    (REPORTS / "FINAL-RELEASE-CANDIDATE-v131.md").write_text(
        "# PrismDB Final Release Candidate v131\n\n"
        f"Overall: {'PASS' if ok else 'FAIL'}\n\n"
        "Version: `1.6.0-rc1-v131-stable-release-candidate`\n"
    )
    print(json.dumps({"ok": ok, "checks": [{k: c[k] for k in ("name", "ok", "required", "seconds")} for c in checks]}, indent=2))
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
