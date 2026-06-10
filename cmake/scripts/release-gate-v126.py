#!/usr/bin/env python3
from __future__ import annotations
import json, pathlib, subprocess, sys, time
ROOT=pathlib.Path(__file__).resolve().parents[2]
REPORTS=ROOT/'reports'; REPORTS.mkdir(exist_ok=True)
checks=[]
def run(name,cmd,required=True,timeout=300):
    start=time.time(); ok=False; out=''
    try:
        p=subprocess.run(cmd,cwd=ROOT,text=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        ok=p.returncode==0; out=p.stdout[-8000:]
    except Exception as e: out=str(e)
    checks.append({'name':name,'ok':ok,'required':required,'seconds':round(time.time()-start,3),'cmd':[str(x) for x in cmd],'output_tail':out})
    print(f"{('PASS' if ok else 'FAIL')} {name} required={required}", flush=True)
    return ok or not required
bin_dir=ROOT/'bin'
exe=lambda n: str((bin_dir/n).with_suffix('.exe') if sys.platform.startswith('win') else bin_dir/n)
run('legacy-name-scan-v126',[sys.executable,'cmake/scripts/legacy-name-scan-v126.py'],True,120)
run('prismdb_tests',[exe('prismdb_tests')],True,300)
run('prismdb_conformance',[exe('prismdb_conformance')],True,300)
run('prismdb_perf_foundation',[exe('prismdb_perf_foundation')],True,300)
run('transaction-visibility-gate-v126',[sys.executable,'cmake/scripts/transaction-visibility-gate-v126.py'],True,240)
ok=all(c['ok'] or not c['required'] for c in checks)
summary={'ok':ok,'version':'v126','checks':checks}
(REPORTS/'release-gate-v126.json').write_text(json.dumps(summary,indent=2))
(REPORTS/'release-gate-v126.md').write_text('\n'.join(['# PrismDB v126 Final Regression Gate','',f"Overall: {'PASS' if ok else 'FAIL'}",'']+[f"- {'PASS' if c['ok'] else 'FAIL'} `{c['name']}` required={c['required']} seconds={c['seconds']}" for c in checks])+'\n')
print(json.dumps({'ok':ok,'checks':[{k:c[k] for k in ('name','ok','required','seconds')} for c in checks]},indent=2))
raise SystemExit(0 if ok else 1)
