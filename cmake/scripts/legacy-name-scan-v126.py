#!/usr/bin/env python3
"""Fails if legacy pre-Prism text reappears in packaged source."""
from __future__ import annotations
import re, pathlib, json
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT/'reports'; REPORTS.mkdir(exist_ok=True)
legacy = chr(65)+'st'+'er'
legacy_lower = legacy.lower()
legacy_upper = legacy.upper()
patterns = [
    re.compile(legacy),
    re.compile(legacy_upper),
    re.compile(r'\b' + legacy_lower + r'\b'),
    re.compile(legacy_lower + r'::'),
    re.compile(r'namespace\s+' + legacy_lower),
    re.compile(legacy_lower + 'db', re.I),
]
skip_parts = {'build','bin','.git','__pycache__'}
skip_suffix = {'.zip','.png','.jpg','.jpeg','.ico','.exe','.obj','.o','.a'}
hits=[]
for p in ROOT.rglob('*'):
    if not p.is_file(): continue
    rel = p.relative_to(ROOT)
    if any(part in skip_parts for part in rel.parts) or p.suffix.lower() in skip_suffix: continue
    try: text=p.read_text(errors='ignore')
    except Exception: continue
    for i,line in enumerate(text.splitlines(),1):
        if any(rx.search(line) for rx in patterns): hits.append({'file':str(rel),'line':i,'text':line[:240]})
summary={'ok': not hits, 'hit_count': len(hits), 'hits': hits[:200]}
(REPORTS/'legacy-name-scan-v126.json').write_text(json.dumps(summary,indent=2))
(REPORTS/'legacy-name-scan-v126.md').write_text('# Legacy Name Scan v126\n\n' + f"Overall: {'PASS' if summary['ok'] else 'FAIL'}\n\nHits: {len(hits)}\n")
print(json.dumps(summary,indent=2))
raise SystemExit(0 if summary['ok'] else 1)
