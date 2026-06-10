# Soak and Recovery Matrix

The soak and recovery scripts are designed for dedicated validation machines, not quick CI.

Scripts:

- `cmake/scripts/long-soak-v130.py`
- `cmake/scripts/recovery-matrix-v130.py`
- `cmake/scripts/soak-recovery-gate-v130.py`

Recommended final validation:

```bash
python3 cmake/scripts/soak-recovery-gate-v130.py --quick
python3 cmake/scripts/soak-recovery-gate-v130.py --hours 24
```
