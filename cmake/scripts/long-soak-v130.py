#!/usr/bin/env python3
"""Long-running PrismDB transaction/index soak harness."""
from __future__ import annotations
import argparse, json, pathlib, subprocess, tempfile, time
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'

def run_aql(data: pathlib.Path, script: str, timeout: int = 300) -> tuple[bool, str]:
    p = subprocess.run([str(ROOT / 'bin' / 'prismdb'), str(data)], input=script, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
    return p.returncode == 0, p.stdout

def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--seconds', type=float, default=30.0)
    ap.add_argument('--quick', action='store_true')
    args = ap.parse_args()
    seconds = 5.0 if args.quick else args.seconds
    REPORTS.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='prismdb-soak-v130-') as td:
        data = pathlib.Path(td) / 'data'
        init = 'table users { id int primary; name string; balance int index; }\n'
        ok, out = run_aql(data, init)
        if not ok:
            summary = {'ok': False, 'phase': 'init', 'output_tail': out[-4000:]}
        else:
            start = time.time(); loops = 0; failures = []
            while time.time() - start < seconds:
                base = loops * 10
                script = ''.join([
                    f'begin;\n',
                    f'insert users {{ id: {base + 1}; name: "u{base + 1}"; balance: {base + 10}; }}\n',
                    f'insert users {{ id: {base + 2}; name: "u{base + 2}"; balance: {base + 20}; }}\n',
                    'commit;\n',
                    f'select users where id == {base + 1};\n',
                    f'begin;\ninsert users {{ id: {base + 3}; name: "rollback"; balance: 0; }}\nrollback;\n',
                    f'select users where id == {base + 3};\n',
                    'checkpoint;\n'
                ])
                ok, out = run_aql(data, script)
                if not ok:
                    failures.append({'loop': loops, 'output_tail': out[-2000:]})
                    break
                loops += 1
            summary = {'ok': not failures, 'seconds': round(time.time() - start, 3), 'loops': loops, 'failures': failures[:5]}
    (REPORTS / 'long-soak-v130.json').write_text(json.dumps(summary, indent=2) + '\n')
    (REPORTS / 'long-soak-v130.md').write_text('# Long Soak v130\n\n' + f"Overall: {'PASS' if summary['ok'] else 'FAIL'}\n\n```json\n{json.dumps(summary, indent=2)}\n```\n")
    print(json.dumps(summary, indent=2))
    return 0 if summary['ok'] else 1
if __name__ == '__main__': raise SystemExit(main())
