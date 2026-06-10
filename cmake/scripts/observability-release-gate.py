#!/usr/bin/env python3
import argparse, json, platform, re, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'data' / 'reports'

CHECKS = [
    ('WebAdmin health API', 'src/webadmin/http.cpp', ['route == "/health"', 'health']),
    ('WebAdmin metrics API', 'src/webadmin/http.cpp', ['route == "/metrics"', 'metrics']),
    ('WebAdmin events API', 'src/webadmin/http.cpp', ['route == "/events"', 'events']),
    ('WebAdmin ops API', 'src/webadmin/http.cpp', ['route == "/ops"', 'release_gate']),
    ('Runtime metrics module', 'src/runtime/metrics.cpp', ['Metrics', 'latency', 'snapshot']),
    ('Admin release report', 'src/app/admin_main.cpp', ['release-report', 'ops-check']),
    ('Production gate script', 'cmake/scripts/production-gate.py', ['production-readiness', 'source-audit', 'mysql-compat-suite']),
]


def run_check(name, rel, terms):
    path = ROOT / rel
    text = path.read_text(errors='ignore') if path.exists() else ''
    missing = [term for term in terms if term not in text]
    return {
        'name': name,
        'path': rel,
        'exists': path.exists(),
        'ok': path.exists() and not missing,
        'missing': missing,
        'bytes': path.stat().st_size if path.exists() else 0,
    }


def main():
    ap = argparse.ArgumentParser(description='Validate PrismDB observability and release-readiness hooks.')
    ap.add_argument('--report-only', action='store_true')
    args = ap.parse_args()
    REPORTS.mkdir(parents=True, exist_ok=True)

    checks = [run_check(*item) for item in CHECKS]
    ok = all(item['ok'] for item in checks)
    report = {
        'version': (ROOT / 'VERSION').read_text().strip(),
        'gate': 'observability-release-v56',
        'ok': ok,
        'timestamp_utc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
        'platform': platform.platform(),
        'python': sys.version.split()[0],
        'checks': checks,
        'coverage': {
            'health': any(c['name'].endswith('health API') and c['ok'] for c in checks),
            'metrics': any(c['name'].endswith('metrics API') and c['ok'] for c in checks),
            'events': any(c['name'].endswith('events API') and c['ok'] for c in checks),
            'release_gate': any('Production gate' in c['name'] and c['ok'] for c in checks),
        },
    }
    (REPORTS / 'observability-release-v56.json').write_text(json.dumps(report, indent=2))
    lines = ['# PrismDB Observability + Release Gate v56', '', f'Overall: {"PASS" if ok else "FAIL"}', '']
    for item in checks:
        lines.append(f'- {"PASS" if item["ok"] else "FAIL"}: {item["name"]} — `{item["path"]}`')
        if item['missing']:
            lines.append(f'  - missing: {", ".join(item["missing"])}')
    lines.append('')
    lines.append('## Coverage')
    for key, value in report['coverage'].items():
        lines.append(f'- {key}: {"yes" if value else "no"}')
    (REPORTS / 'observability-release-v56.md').write_text('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    return 0 if ok or args.report_only else 1

if __name__ == '__main__':
    raise SystemExit(main())
