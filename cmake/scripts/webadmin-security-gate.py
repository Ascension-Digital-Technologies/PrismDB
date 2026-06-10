#!/usr/bin/env python3
import json, os, platform, re, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / 'data' / 'reports'


def main():
    REPORTS.mkdir(parents=True, exist_ok=True)
    main_cpp = ROOT / 'src/app/webadmin_main.cpp'
    http_hpp = ROOT / 'include/PrismDB/webadmin/http.hpp'
    http_cpp = ROOT / 'src/webadmin/http.cpp'
    ui = ROOT / 'data/webadmin/index.html'
    checks = []

    def check(name, ok, detail=''):
        checks.append({'name': name, 'ok': bool(ok), 'detail': detail})

    text_main = main_cpp.read_text() if main_cpp.exists() else ''
    text_hpp = http_hpp.read_text() if http_hpp.exists() else ''
    text_http = http_cpp.read_text() if http_cpp.exists() else ''
    text_ui = ui.read_text() if ui.exists() else ''

    check('auth-required-default-option', 'bool require_auth = true' in text_hpp)
    check('startup-requires-token-by-default', 'PRISMDB_WEBADMIN_TOKEN' in text_main and 'PRISMDB_WEBADMIN_ALLOW_NO_AUTH' in text_main and 'return 2' in text_main)
    check('dev-bypass-explicitly-named', 'ALLOW_NO_AUTH' in text_main and 'Do not use this in production' in text_main)
    check('protected-api-401', 'unauthorized' in text_http and '401' in text_http)
    check('login-route-present', 'route == "/login"' in text_http)
    check('frontend-token-storage-present', 'localStorage' in text_ui and ('prismdb' in text_ui.lower() or 'prism' in text_ui.lower()))
    check('dangerous-sql-warning-present', 'DELETE without WHERE' in text_ui and 'High-risk SQL' in text_ui)

    ok = all(c['ok'] for c in checks)
    report = {'version': (ROOT / 'VERSION').read_text().strip(), 'gate': 'webadmin-security-v55', 'ok': ok, 'platform': platform.platform(), 'checks': checks}
    (REPORTS / 'webadmin-security-v55.json').write_text(json.dumps(report, indent=2))
    lines = ['# PrismDB WebAdmin Security Gate v55', '', f'Overall: {"PASS" if ok else "FAIL"}', '']
    for c in checks:
        lines.append(f'- {"PASS" if c["ok"] else "FAIL"}: {c["name"]}')
    lines += ['', '## Security default', 'WebAdmin now requires `PRISMDB_WEBADMIN_TOKEN` by default. Local unauthenticated development requires explicit `PRISMDB_WEBADMIN_ALLOW_NO_AUTH=1`.']
    (REPORTS / 'webadmin-security-v55.md').write_text('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    return 0 if ok else 1

if __name__ == '__main__':
    raise SystemExit(main())
