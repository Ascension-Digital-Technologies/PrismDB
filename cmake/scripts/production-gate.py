#!/usr/bin/env python3
import argparse, json, os, platform, shutil, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'data' / 'reports'

TARGETS = [
    'prismdb',
    'prismdb-admin',
    'prismdb-webadmin',
    'prismdb_crash',
    'prismdb_production_transactions',
    'prismdb_conformance',
]


def run_step(name, cmd, timeout=240, required=True):
    started = time.time()
    try:
        proc = subprocess.run(cmd, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        ok = proc.returncode == 0
        return {
            'name': name,
            'cmd': cmd,
            'ok': ok,
            'required': required,
            'returncode': proc.returncode,
            'seconds': round(time.time() - started, 3),
            'output_tail': proc.stdout[-6000:],
        }
    except subprocess.TimeoutExpired as exc:
        return {
            'name': name,
            'cmd': cmd,
            'ok': False,
            'required': required,
            'timeout': True,
            'seconds': round(time.time() - started, 3),
            'output_tail': (exc.stdout or '')[-6000:] if isinstance(exc.stdout, str) else '',
        }


def main():
    ap = argparse.ArgumentParser(description='Run the PrismDB production-readiness gate.')
    ap.add_argument('--build-dir', default='build/production-gate', help='CMake build directory')
    ap.add_argument('--skip-build', action='store_true', help='Skip configure/build and run script/report gates only')
    ap.add_argument('--timeout', type=int, default=240, help='Timeout per step in seconds')
    args = ap.parse_args()

    REPORTS.mkdir(parents=True, exist_ok=True)
    build_dir = ROOT / args.build_dir
    steps = []

    if not args.skip_build:
        generator = ['cmake', '-S', '.', '-B', str(build_dir), '-DCMAKE_BUILD_TYPE=Release']
        steps.append(run_step('configure', generator, args.timeout))
        if steps[-1]['ok']:
            steps.append(run_step('build-production-targets', ['cmake', '--build', str(build_dir), '--config', 'Release', '--target', *TARGETS], args.timeout))
            steps.append(run_step('ctest-production-subset', ['ctest', '--test-dir', str(build_dir), '--output-on-failure', '-R', 'prismdb_(basic|conformance|crash|production_transactions)'], args.timeout))
    else:
        steps.append({'name': 'build', 'ok': True, 'required': False, 'skipped': True, 'reason': '--skip-build set'})

    script_steps = [
        ('source-audit', [sys.executable, str(ROOT / 'cmake/scripts/source-audit.py')]),
        ('source-size-gate', [sys.executable, str(ROOT / 'cmake/scripts/source-size-gate.py')]),
        ('mysql-compat-suite', [sys.executable, str(ROOT / 'cmake/scripts/mysql-compat-suite.py')]),
        ('webadmin-security-gate', [sys.executable, str(ROOT / 'cmake/scripts/webadmin-security-gate.py')]),
        ('backup-recovery-gate', [sys.executable, str(ROOT / 'cmake/scripts/backup-recovery-gate.py'), '--report-only']),
        ('replication-readiness-gate', [sys.executable, str(ROOT / 'cmake/scripts/replication-readiness-gate.py'), '--report-only']),
        ('observability-release-gate', [sys.executable, str(ROOT / 'cmake/scripts/observability-release-gate.py'), '--report-only']),
    ]
    for name, cmd in script_steps:
        if Path(cmd[1]).exists():
            steps.append(run_step(name, cmd, args.timeout))
        else:
            steps.append({'name': name, 'ok': False, 'required': True, 'missing': cmd[1]})

    required_ok = all(step.get('ok') or not step.get('required', True) for step in steps)
    report = {
        'version': (ROOT / 'VERSION').read_text().strip() if (ROOT / 'VERSION').exists() else 'unknown',
        'gate': 'production-readiness-v56',
        'ok': required_ok,
        'platform': platform.platform(),
        'python': sys.version.split()[0],
        'steps': steps,
    }
    (REPORTS / 'production-readiness-v56.json').write_text(json.dumps(report, indent=2))

    lines = ['# PrismDB Production Readiness v56', '', f'Overall: {"PASS" if required_ok else "FAIL"}', '']
    for step in steps:
        status = 'PASS' if step.get('ok') else ('SKIP' if step.get('skipped') else 'FAIL')
        lines.append(f'- {status}: {step["name"]} ({step.get("seconds", 0)}s)')
    lines.append('')
    lines.append('## Notes')
    lines.append('- This gate covers items 1-8 of the production-readiness push: build/test gate, crash safety, transaction/concurrency correctness, SQL compatibility, backup/recovery readiness, WebAdmin security defaults, replication readiness, and observability/release validation.')
    lines.append('- Run without `--skip-build` on local Linux/Windows release machines before tagging a production release.')
    (REPORTS / 'production-readiness-v56.md').write_text('\n'.join(lines) + '\n')

    print('\n'.join(lines))
    return 0 if required_ok else 1

if __name__ == '__main__':
    raise SystemExit(main())
