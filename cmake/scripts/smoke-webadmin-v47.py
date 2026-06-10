#!/usr/bin/env python3
from pathlib import Path
import sys
root = Path(__file__).resolve().parents[1]
html = root / "data" / "webadmin" / "index.html"
http = root / "src" / "webadmin" / "http.cpp"
required_html = [
    'data-tab="schema-admin"', 'data-tab="config"', 'data-tab="events"',
    'schema-add-column-btn', 'schema-rename-table-btn', 'reload-config-btn', 'reload-events-btn'
]
required_cpp = [
    '"/admin/add-column"', '"/admin/drop-column"', '"/admin/rename-table"',
    '"/admin/truncate-table"', '"/config"', '"/config/validate"', '"/events"'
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
    print("webadmin_v47_smoke=fail")
    for item in missing:
        print("missing=" + item)
    sys.exit(1)
print("webadmin_v47_smoke=pass")
print("tabs=schema-admin,config,events")
print("api=schema-actions,config,events")
