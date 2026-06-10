# Security Policy

Please report security issues privately to the repository owner. Do not open public GitHub issues for vulnerabilities.

## Supported version

The current supported release-candidate package is:

```text
1.6.0-rc1-v131-stable-release-candidate
```

## Security-sensitive areas

- MySQL authentication and privilege catalog.
- TLS/mTLS configuration and certificate handling.
- WAL, checkpoint, backup, restore, and recovery integrity.
- Filesystem paths used by import/export, backup, restore, web admin, and service scripts.
- Web/admin HTTP endpoints.
- Audit records and access-control decisions.

## Responsible disclosure expectations

When reporting an issue, include the affected component, a minimal reproduction, expected impact, and any relevant logs. Please avoid sharing exploit details publicly until a fix is available.
