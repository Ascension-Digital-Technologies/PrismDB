# Scripts

User-facing scripts live under `scripts/linux/` and `scripts/windows/`.

## Linux

```bash
scripts/linux/build.sh
scripts/linux/test.sh
scripts/linux/bench.sh 10000
scripts/linux/run-server.sh
scripts/linux/run-mysql.sh
scripts/linux/release-gate.sh
scripts/linux/package.sh
scripts/linux/clean.sh
```

## Windows

```bat
scripts\windows\build.bat
scripts\windows\test.bat
scripts\windows\bench.bat 10000
scripts\windows\run-server.bat
scripts\windows\run-mysql.bat
scripts\windows\release-gate.bat
scripts\windows\package.bat
scripts\windows\clean.bat
```

Internal validation and compatibility scripts remain under `cmake/scripts/` because release gates call them directly.
