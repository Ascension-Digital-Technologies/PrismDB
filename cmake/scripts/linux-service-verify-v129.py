#!/usr/bin/env python3
from __future__ import annotations
import json, pathlib, os
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'
FILES = ['installer/linux/install-prismdb.sh','installer/linux/uninstall-prismdb.sh','installer/linux/install-service-prismdb.sh','installer/linux/uninstall-service-prismdb.sh','installer/linux/verify-install-prismdb.sh','installer/linux/prismdb-mysql.service','installer/linux/prismdb-server.service','installer/linux/prismdb.logrotate','installer/linux/prismdb.conf']

def main():
    failures=[]; text=''
    for rel in FILES:
        p=ROOT/rel
        if not p.exists(): failures.append(f'missing:{rel}')
        else:
            text += p.read_text(errors='ignore') + '\n'
            if p.suffix=='.sh' and not os.access(p, os.X_OK): failures.append(f'not-executable:{rel}')
    for token in ['/opt/prismdb','/var/lib/prismdb','/var/log/prismdb','systemctl daemon-reload','ReadWritePaths=/var/lib/prismdb /var/log/prismdb']:
        if token not in text: failures.append(f'missing-token:{token}')
    summary={'ok':not failures,'failures':failures}
    REPORTS.mkdir(exist_ok=True); (REPORTS/'linux-service-verify-v129.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(summary,indent=2)); return 0 if summary['ok'] else 1
if __name__=='__main__': raise SystemExit(main())
