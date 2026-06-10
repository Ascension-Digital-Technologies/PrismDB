# Contributing to PrismDB

Thank you for helping improve PrismDB.

## Local checklist

Run the standard checks before opening a pull request:

```bash
scripts/linux/build.sh
scripts/linux/test.sh
scripts/linux/bench.sh 10000
```

Windows:

```bat
scripts\windows\build.bat
scripts\windows\test.bat
scripts\windows\bench.bat 10000
```

For release-candidate work, also run:

```bash
scripts/linux/release-gate.sh
```

## Code style

- Use C++20.
- Keep hot-path code allocation-aware.
- Keep public APIs documented when behavior is non-obvious.
- Preserve transaction visibility, WAL, checkpoint, tombstone, and recovery semantics.
- Avoid mixing compatibility glue into storage hot paths.
- Keep project branding consistent: PrismDB for user-facing names and `prism` for the internal namespace.

## Pull requests

Please include:

- What changed.
- Why it changed.
- Tests and benchmarks run.
- Any compatibility, format, protocol, or operational impact.
