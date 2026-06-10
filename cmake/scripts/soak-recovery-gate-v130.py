#!/usr/bin/env python3
from __future__ import annotations
import argparse, subprocess, sys, pathlib, json
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'

def run(name, cmd):
    p = subprocess.run(cmd, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return {'name': name, 'ok': p.returncode == 0, 'output_tail': p.stdout[-3000:]}

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--quick', action='store_true'); ap.add_argument('--hours', type=float, default=0.0); args = ap.parse_args()
    seconds = max(5.0, args.hours * 3600) if args.hours else 5.0
    results = [
        run('long-soak-v130', [sys.executable, 'cmake/scripts/long-soak-v130.py', '--seconds', str(seconds)] + (['--quick'] if args.quick else [])),
        run('recovery-matrix-v130', [sys.executable, 'cmake/scripts/recovery-matrix-v130.py'] + (['--quick'] if args.quick else [])),
    ]
    summary = {'ok': all(r['ok'] for r in results), 'results': results}
    REPORTS.mkdir(exist_ok=True)
    (REPORTS / 'soak-recovery-gate-v130.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(summary, indent=2)); return 0 if summary['ok'] else 1
if __name__ == '__main__': raise SystemExit(main())
