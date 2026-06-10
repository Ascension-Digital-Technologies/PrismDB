#!/usr/bin/env python3
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[1]
html = root / "data" / "webadmin" / "index.html"
http = root / "src" / "webadmin" / "http.cpp"
required_html = [
    'data-tab="backup"', 'data-tab="indexes"', 'data-tab="admin"',
    'backup-path', 'index-name', 'admin-session'
]
required_cpp = [
    '"/admin/backup"', '"/admin/backup-verify"', '"/admin/indexes"',
    '"/admin/create-index"', '"/session"'
]
missing = []
text_html = html.read_text(encoding='utf-8')
text_cpp = http.read_text(encoding='utf-8')
for item in required_html:
    if item not in text_html:
        missing.append(f"html:{item}")
for item in required_cpp:
    if item not in text_cpp:
        missing.append(f"cpp:{item}")
if missing:
    print("webadmin_v46_smoke=fail")
    for item in missing:
        print("missing=" + item)
    sys.exit(1)
print("webadmin_v46_smoke=pass")
print("tabs=backup,indexes,admin")
print("api=session,backup,indexes")
