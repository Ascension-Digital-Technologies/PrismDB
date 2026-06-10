#!/usr/bin/env python3
from pathlib import Path
import sys
WARN = int(sys.argv[1]) if len(sys.argv) > 1 else 500
FAIL = int(sys.argv[2]) if len(sys.argv) > 2 else 900
root = Path(__file__).resolve().parents[1]
waivers = {
    "src/core/database.cpp": "legacy facade split in progress; v37/v40 moved ops files out, remaining split planned",
}
rows = []
failed = False
for path in sorted((root / "src").rglob("*")):
    if path.suffix not in {".cpp", ".hpp", ".h"}:
        continue
    rel = path.relative_to(root).as_posix()
    try:
        lines = path.read_text(errors="replace").count("\n") + 1
    except Exception as exc:
        rows.append((rel, 0, "ERROR", str(exc)))
        failed = True
        continue
    status = "ok"
    note = ""
    if lines > FAIL:
        if rel in waivers:
            status = "waived"
            note = waivers[rel]
        else:
            status = "fail"
            failed = True
    elif lines > WARN:
        status = "warn"
    rows.append((rel, lines, status, note))
rows.sort(key=lambda r: r[1], reverse=True)
print("PrismDB source size gate")
print(f"warn_over={WARN}")
print(f"fail_over={FAIL}")
for rel, lines, status, note in rows:
    if status != "ok" or lines >= WARN:
        suffix = f" note={note}" if note else ""
        print(f"{status:6} {lines:5d} {rel}{suffix}")
if failed:
    print("status failed")
    sys.exit(1)
print("status passed")
