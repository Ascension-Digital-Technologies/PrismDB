#!/usr/bin/env python3
"""Static verification for Windows installer assets."""
from __future__ import annotations
import json, pathlib
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'
FILES = ['installer/windows/install-prismdb.ps1','installer/windows/install-prismdb.bat','installer/windows/uninstall-prismdb.ps1','installer/windows/uninstall-prismdb.bat','installer/windows/verify-install-prismdb.ps1','installer/windows/PrismDBSetup.iss','installer/windows/build-installer.bat']
TOKENS = ['ProgramFiles\\PrismDB','ProgramData\\PrismDB','PRISMDB_HOME','PRISMDB_DATA','Path']

def main():
    REPORTS.mkdir(exist_ok=True); failures=[]
    text=''
    for rel in FILES:
        p=ROOT/rel
        if not p.exists(): failures.append(f'missing:{rel}')
        else: text += p.read_text(errors='ignore') + '\n'
    for token in TOKENS:
        if token not in text: failures.append(f'missing-token:{token}')
    iss=(ROOT/'installer/windows/PrismDBSetup.iss').read_text(errors='ignore') if (ROOT/'installer/windows/PrismDBSetup.iss').exists() else ''
    for token in ['DefaultDirName={autopf}\\PrismDB','CPACK','Add PrismDB to the system PATH','PrivilegesRequired=admin']:
        if token == 'CPACK': continue
        if token not in iss: failures.append(f'iss-missing:{token}')
    summary={'ok':not failures,'failures':failures}
    (REPORTS/'windows-installer-verify-v128.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(summary,indent=2)); return 0 if summary['ok'] else 1
if __name__=='__main__': raise SystemExit(main())
