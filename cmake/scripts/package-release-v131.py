#!/usr/bin/env python3
"""Create a clean PrismDB v131 GitHub-ready source package."""
from __future__ import annotations

import hashlib
import json
import os
import pathlib
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORTS = ROOT / "reports"
DIST = ROOT / "dist"
DEFAULT_OUT = DIST / "prismdb-v131-github-ready.zip"
OUT = pathlib.Path(os.environ.get("PRISMDB_PACKAGE_OUT", str(DEFAULT_OUT))).resolve()

SKIP_PARTS = {
    ".git",
    "build",
    "bin",
    "dist",
    "releases",
    "__pycache__",
    ".pytest_cache",
}
SKIP_TOP_LEVEL = {
    "reports",
}
SKIP_SUFFIXES = {
    ".o",
    ".obj",
    ".a",
    ".lib",
    ".so",
    ".dll",
    ".dylib",
    ".exe",
    ".pdb",
    ".ilk",
    ".pyc",
    ".zip",
    ".tgz",
    ".gz",
    ".tmp",
    ".log",
}


def include_file(path: pathlib.Path) -> bool:
    rel = path.relative_to(ROOT)
    if rel.parts and rel.parts[0] in SKIP_TOP_LEVEL:
        return False
    if any(part in SKIP_PARTS for part in rel.parts):
        return False
    if len(rel.parts) >= 2 and rel.parts[0] == "data" and rel.parts[1] == "reports":
        return rel.name == ".gitkeep"
    if path.suffix.lower() in SKIP_SUFFIXES:
        return False
    return True


def sha256(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> int:
    REPORTS.mkdir(exist_ok=True)
    DIST.mkdir(exist_ok=True)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    if OUT.exists():
        OUT.unlink()

    files = [p for p in sorted(ROOT.rglob("*")) if p.is_file() and include_file(p)]
    with zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in files:
            rel = path.relative_to(ROOT).as_posix()
            archive.write(path, f"prismdb-v131-github-ready/{rel}")

    manifest = {
        "ok": True,
        "version": (ROOT / "VERSION").read_text().strip(),
        "package": str(OUT),
        "package_sha256": sha256(OUT),
        "file_count": len(files),
    }
    (REPORTS / "package-release-v131.json").write_text(json.dumps(manifest, indent=2) + "\n")
    (REPORTS / "package-release-v131.md").write_text(
        "# PrismDB v131 Package\n\n"
        f"Package: `{OUT.name}`\n\n"
        f"SHA-256: `{manifest['package_sha256']}`\n\n"
        f"File count: `{len(files)}`\n"
    )
    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
