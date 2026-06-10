#!/usr/bin/env python3
"""PrismDB v126 transaction/index visibility regression gate."""
from __future__ import annotations
import json, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'; REPORTS.mkdir(exist_ok=True)
BIN = ROOT / 'bin' / ('prismdb.exe' if sys.platform.startswith('win') else 'prismdb')

def run(data: pathlib.Path, script: str) -> tuple[bool, str]:
    p = subprocess.run([str(BIN), str(data)], input=script, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
    return p.returncode == 0, p.stdout

def main() -> int:
    if not BIN.exists():
        out = {'ok': False, 'reason': 'missing prismdb binary', 'binary': str(BIN)}
        (REPORTS/'transaction-visibility-gate-v126.json').write_text(json.dumps(out, indent=2))
        print(json.dumps(out, indent=2)); return 2
    with tempfile.TemporaryDirectory(prefix='prismdb-tx-v126-') as td:
        data = pathlib.Path(td) / 'data'
        script = '''
table accounts { id int primary; owner string index unique; email string index unique; balance decimal; };
begin;
insert accounts { id: 1; owner: "alice"; email: "alice@example.com"; balance: 10.00; };
select accounts where id == 1;
commit;
select accounts where id == 1;
select accounts where owner == "alice";
begin;
insert accounts { id: 2; owner: "rollback"; email: "rollback@example.com"; balance: 20.00; };
rollback;
select accounts where id == 2;
begin;
insert accounts { id: 3; owner: "bob"; email: "bob@example.com"; balance: 30.00; };
update accounts where id == 1 { owner: "alice2"; balance: 11.00; };
delete accounts where id == 3;
commit;
select accounts where owner == "alice2";
select accounts where owner == "alice";
select accounts where id == 3;
checkpoint;
'''
        ok1, out1 = run(data, script)
        reopen = '''
select accounts where id == 1;
select accounts where owner == "alice2";
select accounts where email == "alice@example.com";
select accounts where id == 2;
select accounts where id == 3;
recover;
select accounts where owner == "alice2";
'''
        ok2, out2 = run(data, reopen)
        combined = out1 + '\n--- reopen ---\n' + out2
        required = [
            'alice', 'alice2', 'checkpoint complete', 'recovery complete'
        ]
        # Ensure rows we expect to stay hidden do not leak by checking the old/rollback names are absent from final select surfaces.
        hidden_ok = ('rollback@example.com' not in combined) and ('bob@example.com' not in combined)
        markers_ok = all(x in combined for x in required) and hidden_ok
        summary = {'ok': ok1 and ok2 and markers_ok, 'process_ok': ok1 and ok2, 'markers_ok': markers_ok, 'hidden_ok': hidden_ok, 'output_tail': combined[-8000:]}
    (REPORTS/'transaction-visibility-gate-v126.json').write_text(json.dumps(summary, indent=2))
    (REPORTS/'transaction-visibility-gate-v126.md').write_text('# PrismDB v126 Transaction Visibility Gate\n\n' + f"Overall: {'PASS' if summary['ok'] else 'FAIL'}\n\n```text\n{summary['output_tail']}\n```\n")
    print(json.dumps(summary, indent=2))
    return 0 if summary['ok'] else 1
if __name__ == '__main__':
    raise SystemExit(main())
