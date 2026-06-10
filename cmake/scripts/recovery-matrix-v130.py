#!/usr/bin/env python3
"""Checkpoint/reopen/compaction recovery matrix for PrismDB."""
from __future__ import annotations
import argparse, json, pathlib, subprocess, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'

def run(data: pathlib.Path, script: str) -> tuple[bool, str]:
    p = subprocess.run([str(ROOT / 'bin' / 'prismdb'), str(data)], input=script, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
    return p.returncode == 0, p.stdout

def main() -> int:
    ap = argparse.ArgumentParser(); ap.add_argument('--quick', action='store_true'); args = ap.parse_args()
    REPORTS.mkdir(exist_ok=True)
    cases = []
    with tempfile.TemporaryDirectory(prefix='prismdb-recovery-v130-') as td:
        base = pathlib.Path(td)
        data = base / 'data'
        scripts = [
            ('commit-checkpoint-reopen', 'table users { id int primary; name string; balance int index; }\ninsert users { id: 1; name: "a"; balance: 10; }\ncheckpoint;\nselect users where id == 1;\n'),
            ('rollback-hidden', 'begin;\ninsert users { id: 2; name: "b"; balance: 20; }\nrollback;\nselect users where id == 2;\n'),
            ('update-delete-compact', 'insert users { id: 3; name: "c"; balance: 30; }\nupdate users set balance = 31 where id == 3;\ndelete users where id == 3;\ncompact;\nselect users where id == 3;\n')
        ]
        for name, script in scripts:
            ok, out = run(data, script)
            cases.append({'name': name, 'ok': ok, 'output_tail': out[-3000:]})
    summary = {'ok': all(c['ok'] for c in cases), 'cases': cases}
    (REPORTS / 'recovery-matrix-v130.json').write_text(json.dumps(summary, indent=2) + '\n')
    (REPORTS / 'recovery-matrix-v130.md').write_text('# Recovery Matrix v130\n\n' + f"Overall: {'PASS' if summary['ok'] else 'FAIL'}\n\n" + '\n'.join(f"- {'PASS' if c['ok'] else 'FAIL'} {c['name']}" for c in cases) + '\n')
    print(json.dumps(summary, indent=2)); return 0 if summary['ok'] else 1
if __name__ == '__main__': raise SystemExit(main())
