#!/usr/bin/env python3
"""Report large PrismDB source files and split candidates.

This script is intentionally dependency-free so it can run on Windows/Linux from
any clean checkout. It reports source files by line count and size, then returns
non-zero only when --fail-over is supplied and a file crosses the threshold.
"""
from __future__ import annotations

import argparse
from pathlib import Path

SOURCE_EXTENSIONS = {".cpp", ".cc", ".c", ".hpp", ".hh", ".h"}
DEFAULT_EXCLUDE_DIRS = {".git", "build", "dist", "releases", ".vs", ".idea", "cmake-build-debug"}


def is_source(path: Path) -> bool:
    return path.is_file() and path.suffix.lower() in SOURCE_EXTENSIONS


def iter_sources(root: Path):
    for path in root.rglob("*"):
        if any(part in DEFAULT_EXCLUDE_DIRS for part in path.parts):
            continue
        if is_source(path):
            yield path


def count_lines(path: Path) -> int:
    try:
        return path.read_text(encoding="utf-8", errors="ignore").count("\n") + 1
    except OSError:
        return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Report PrismDB large source files.")
    parser.add_argument("--root", default=".", help="repository root, defaults to current directory")
    parser.add_argument("--top", type=int, default=25, help="number of files to print")
    parser.add_argument("--warn-lines", type=int, default=500, help="line-count warning threshold")
    parser.add_argument("--fail-over", type=int, default=0, help="return non-zero when any file exceeds this many lines")
    args = parser.parse_args()

    root = Path(args.root).resolve()
    rows = []
    for path in iter_sources(root):
        lines = count_lines(path)
        size = path.stat().st_size
        rows.append((lines, size, path.relative_to(root)))
    rows.sort(reverse=True)

    print("PrismDB source size audit")
    print(f"root={root}")
    print(f"source_files={len(rows)} warn_lines={args.warn_lines}")
    print("\nTop files:")
    for lines, size, rel in rows[: args.top]:
        marker = "SPLIT" if lines >= args.warn_lines else "ok"
        print(f"{lines:5d} lines {size/1024:8.1f} KiB {marker:5s} {rel}")

    over = [row for row in rows if row[0] >= args.warn_lines]
    print(f"\nfiles_over_warn_threshold={len(over)}")
    if args.fail_over and any(lines > args.fail_over for lines, _, _ in rows):
        print(f"fail_over_threshold={args.fail_over} exceeded=yes")
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
