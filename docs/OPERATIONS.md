# Operations

This page summarizes the operational workflow for running PrismDB from this source package.

## Runtime directories

Recommended production-style layout:

```text
/etc/prismdb/          configuration
/var/lib/prismdb/      database files
/var/log/prismdb/      logs
/opt/prismdb/bin/      installed binaries
```

Local development defaults are usually kept under the repository root or a temporary data directory.

## Useful commands

Build and test:

```bash
scripts/linux/build.sh
scripts/linux/test.sh
```

Run the native server:

```bash
scripts/linux/run-server.sh
```

Run the MySQL-compatible listener:

```bash
scripts/linux/run-mysql.sh
```

Run the release-candidate gate:

```bash
scripts/linux/release-gate.sh
```

## Generated output

Generated files belong in these ignored locations:

```text
build/
bin/
reports/
data/runtime/
data/tmp/
data/default/
```

Keep generated reports out of commits unless a release process explicitly asks for a frozen report artifact.

## Linux services

Install services:

```bash
sudo installer/linux/install-service-prismdb.sh
```

Common service commands:

```bash
sudo systemctl enable --now prismdb-server.service
sudo systemctl enable --now prismdb-mysql.service
sudo systemctl status prismdb-server.service
sudo systemctl status prismdb-mysql.service
journalctl -u prismdb-server.service -f
journalctl -u prismdb-mysql.service -f
```

## Production validation checklist

Before using a build for production-like workloads, run:

- Unit and conformance tests.
- Crash/recovery checks.
- Transaction visibility gate.
- Backup/restore validation.
- Performance foundation benchmark.
- Long soak and recovery matrix on target hardware.
- External MySQL client compatibility checks when using the MySQL listener.
