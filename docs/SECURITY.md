# Security

PrismDB includes security-oriented foundations and operational checks, but production deployment still requires environment-specific hardening.

## Implemented foundations

- WAL and row integrity checks.
- Audit logging foundation.
- Keyring and crypto scaffolding.
- Authentication and access-control modules.
- Security gates for web admin and release validation.
- Filesystem-aware backup/restore and integrity workflows.

## Production hardening checklist

- Use TLS/mTLS where network listeners are exposed.
- Keep service users least-privileged.
- Store database files and backups on protected volumes.
- Restrict web admin exposure to trusted networks.
- Rotate credentials and secrets outside the repository.
- Run release, recovery, and security gates before deployment.
- Review generated logs/reports for unexpected warnings.

## Reporting vulnerabilities

See the repository-level [Security Policy](../SECURITY.md).
