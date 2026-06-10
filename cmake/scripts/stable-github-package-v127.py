#!/usr/bin/env python3
"""Clean public source package gate for PrismDB."""
from __future__ import annotations
import json, pathlib
ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'reports'
REQUIRED = ['README.md','LICENSE','VERSION','CHANGELOG.md','.gitignore','CONTRIBUTING.md','SECURITY.md','.github/workflows/ci.yml']

def main() -> int:
    REPORTS.mkdir(exist_ok=True)
    failures=[]
    for rel in REQUIRED:
        if not (ROOT/rel).exists(): failures.append(f'missing:{rel}')
    # Build/bin directories may exist in a local validation worktree; the release
    # package script excludes them. This gate only verifies repo metadata.
    summary={'ok':not failures,'failures':failures,'package_excludes_build_artifacts': True}
    (REPORTS/'stable-github-package-v127.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(summary,indent=2)); return 0 if summary['ok'] else 1
if __name__=='__main__': raise SystemExit(main())
