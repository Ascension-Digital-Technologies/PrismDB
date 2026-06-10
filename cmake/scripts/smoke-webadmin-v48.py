#!/usr/bin/env python3
from pathlib import Path
import re
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
html = root / "data" / "webadmin" / "index.html"
server = root / "src" / "webadmin" / "http.cpp"
required_ids = [
    "save-query-btn", "favorite-query-btn", "export-query-csv-btn", "export-query-json-btn",
    "saved-query-list", "builder-table-name", "builder-columns", "builder-sql-preview",
    "builder-add-column-btn", "builder-generate-btn", "builder-create-btn",
    "events-severity", "copy-events-btn", "export-events-btn", "live-events-btn",
]
required_routes = ["/query", "/sql/explain", "/sql/explain-analyze", "/events", "/admin/create-table"]
errors = []
text = html.read_text(encoding="utf-8") if html.exists() else ""
source = server.read_text(encoding="utf-8") if server.exists() else ""
for item in required_ids:
    if f'id="{item}"' not in text:
        errors.append(f"missing ui id: {item}")
for route in required_routes:
    if route not in source:
        errors.append(f"missing server route marker: {route}")
match = re.search(r'<script type="module">(.*?)</script>', text, re.S)
if not match:
    errors.append("missing module script")
else:
    tmp = root / "build" / "webadmin-v48-check.js"
    tmp.parent.mkdir(exist_ok=True)
    tmp.write_text(match.group(1), encoding="utf-8")
    try:
        result = subprocess.run(["node", "--check", str(tmp)], text=True, capture_output=True, timeout=20)
        if result.returncode != 0:
            errors.append("node syntax check failed: " + (result.stderr or result.stdout).strip())
    except FileNotFoundError:
        print("node not found; skipped JS parser check")
    except subprocess.TimeoutExpired:
        errors.append("node syntax check timed out")
if errors:
    print("webadmin v48 smoke failed")
    for e in errors:
        print(" -", e)
    sys.exit(1)
print("webadmin v48 smoke passed")
