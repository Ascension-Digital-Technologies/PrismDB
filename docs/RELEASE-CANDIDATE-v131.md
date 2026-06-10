# PrismDB v131 Stable Release Candidate

Version: `1.6.0-rc1-v131-stable-release-candidate`

This release-candidate package is prepared as a GitHub-ready source tree with cleaned documentation, user-facing scripts, CI, installer assets, release gates, and package tooling.

## Release-candidate gate

```bash
scripts/linux/release-gate.sh
```

Windows:

```bat
scripts\windowselease-gate.bat
```

The gate validates:

- source/package hygiene
- installer metadata checks
- Linux service metadata checks
- legacy-name scan
- unit tests
- conformance tests
- performance foundation benchmark
- transaction visibility regression gate
- package creation

Generated reports are written to `reports/` and ignored by Git.

## External validation still recommended

Before tagging this as production stable, run:

- 24-hour transaction soak
- multi-client MySQL soak
- crash/restart loop
- checkpoint/restore matrix
- compaction during write load
- TLS/mTLS validation
- real external connector matrix
