#!/usr/bin/env python3
"""PrismDB MySQL protocol v5 production-candidate compatibility smoke.

The default mode is source-level and requires no external MySQL client. Optional
`--live` uses raw sockets to verify the server's handshake and command paths.
"""
from __future__ import annotations

import argparse
import json
import pathlib
import socket
import struct
import sys

REQUIRED_FILES = [
    "src/app/mysql_main.cpp",
    "src/app/mysql_tool_main.cpp",
    "src/app/mysql_bridge_main.cpp",
    "src/mysql/protocol.cpp",
    "src/mysql/server.cpp",
    "src/mysql/import_export.cpp",
    "src/webadmin/http.cpp",
    "include/PrismDB/mysql/protocol.hpp",
    "include/PrismDB/mysql/server.hpp",
    "include/PrismDB/mysql/import_export.hpp",
    "data/webadmin/index.html",
    "docs/MYSQL-INTEGRATION-v62.md",
]

REQUIRED_MARKERS = {
    "src/mysql/server.cpp": [
        "COM_INIT_DB",
        "COM_FIELD_LIST",
        "COM_STMT_PREPARE",
        "SHOW CREATE TABLE",
        "SHOW ENGINES",
        "SELECT @@VERSION",
        "SELECT @@PROTOCOL_VERSION",
        "SHOW GLOBAL STATUS",
        "SHOW PLUGINS",
        "SHOW PRIVILEGES",
        "COM_STATISTICS",
    ],
    "src/mysql/import_export.cpp": ["schema-only", "data-only", "batch_size", "format="],
    "data/webadmin/index.html": ["MySQL Migration Wizard", "mysqlIntegration()", "Build Command"],
    "src/webadmin/http.cpp": ["mysql-integration-v62", "migration_wizard"],
}

CLIENT_PROTOCOL_41 = 0x00000200
CLIENT_CONNECT_WITH_DB = 0x00000008
CLIENT_SECURE_CONNECTION = 0x00008000
CLIENT_PLUGIN_AUTH = 0x00080000
CLIENT_DEPRECATE_EOF = 0x01000000


def packet(seq: int, payload: bytes) -> bytes:
    return struct.pack("<I", len(payload))[:3] + bytes([seq]) + payload


def read_packet(sock: socket.socket) -> tuple[int, bytes]:
    header = sock.recv(4)
    if len(header) != 4:
        raise RuntimeError("short mysql packet header")
    length = header[0] | (header[1] << 8) | (header[2] << 16)
    seq = header[3]
    payload = b""
    while len(payload) < length:
        chunk = sock.recv(length - len(payload))
        if not chunk:
            raise RuntimeError("short mysql packet payload")
        payload += chunk
    return seq, payload


def auth_response(user: str = "root", database: str = "prismdb") -> bytes:
    caps = CLIENT_PROTOCOL_41 | CLIENT_CONNECT_WITH_DB | CLIENT_SECURE_CONNECTION | CLIENT_PLUGIN_AUTH | CLIENT_DEPRECATE_EOF
    payload = struct.pack("<I", caps)
    payload += struct.pack("<I", 16 * 1024 * 1024)
    payload += bytes([33])
    payload += bytes(23)
    payload += user.encode() + b"\0"
    payload += b"\0"  # length-coded auth response length 0 for unauthenticated local smoke
    payload += database.encode() + b"\0"
    payload += b"mysql_native_password\0"
    return packet(1, payload)


def command_packet(seq: int, command: int, payload: bytes = b"") -> bytes:
    return packet(seq, bytes([command]) + payload)


def drain_result(sock: socket.socket) -> bytes:
    _, first = read_packet(sock)
    first_byte = first[:1]
    if first_byte in (b"\x00", b"\xff"):
        return first
    packets = [first]
    # Resultsets in the compatibility server end with OK packets. Drain until OK/ERR after rows.
    for _ in range(32):
        _, payload = read_packet(sock)
        packets.append(payload)
        if payload[:1] in (b"\x00", b"\xff") and len(packets) > 2:
            break
    return b"".join(packets)


def live_smoke(host: str, port: int) -> dict[str, object]:
    out: dict[str, object] = {}
    with socket.create_connection((host, port), timeout=5) as sock:
        seq, handshake = read_packet(sock)
        out["handshake_protocol"] = handshake[0] if handshake else None
        out["handshake_seq"] = seq
        sock.sendall(auth_response())
        _, ok = read_packet(sock)
        out["auth_ok"] = ok[:1] == b"\x00"
        commands = [
            ("ping", command_packet(0, 0x0E)),
            ("select_database", command_packet(0, 0x03, b"SELECT DATABASE()")),
            ("show_create", command_packet(0, 0x03, b"SHOW CREATE TABLE system_catalog")),
            ("show_columns", command_packet(0, 0x03, b"SHOW COLUMNS FROM system_catalog")),
            ("show_engines", command_packet(0, 0x03, b"SHOW ENGINES")),
            ("show_status", command_packet(0, 0x03, b"SHOW STATUS")),
            ("show_global_status", command_packet(0, 0x03, b"SHOW GLOBAL STATUS")),
            ("show_plugins", command_packet(0, 0x03, b"SHOW PLUGINS")),
            ("show_privileges", command_packet(0, 0x03, b"SHOW PRIVILEGES")),
            ("show_processlist", command_packet(0, 0x03, b"SHOW PROCESSLIST")),
            ("show_grants", command_packet(0, 0x03, b"SHOW GRANTS")),
            ("info_schema_columns", command_packet(0, 0x03, b"SELECT * FROM information_schema.columns")),
            ("select_last_insert_id", command_packet(0, 0x03, b"SELECT LAST_INSERT_ID()")),
            ("select_now", command_packet(0, 0x03, b"SELECT NOW()")),
            ("select_version_var", command_packet(0, 0x03, b"SELECT @@version")),
            ("select_protocol_version", command_packet(0, 0x03, b"SELECT @@protocol_version")),
            ("select_foreign_key_checks", command_packet(0, 0x03, b"SELECT @@foreign_key_checks")),
            ("limit_rewrite", command_packet(0, 0x03, b"SELECT * FROM `system_catalog` LIMIT 5,10")),
            ("statistics", command_packet(0, 0x09)),
            ("init_db", command_packet(0, 0x02, b"prismdb")),
            ("field_list", command_packet(0, 0x04, b"system_catalog\0")),
            ("prepare", command_packet(0, 0x16, b"SELECT VERSION()")),
            ("process_info", command_packet(0, 0x0A)),
            ("refresh", command_packet(0, 0x07)),
            ("debug", command_packet(0, 0x0D)),
        ]
        for name, cmd in commands:
            sock.sendall(cmd)
            payload = drain_result(sock)
            out[name] = bool(payload) and payload[:1] != b"\xff"
        sock.sendall(command_packet(0, 0x01))
    out["ok"] = all(v for k, v in out.items() if k not in {"handshake_protocol", "handshake_seq"}) and out.get("handshake_protocol") == 10
    return out


def source_smoke(root: pathlib.Path) -> dict[str, object]:
    missing = [p for p in REQUIRED_FILES if not (root / p).exists()]
    marker_results = {}
    for rel, markers in REQUIRED_MARKERS.items():
        text = (root / rel).read_text(encoding="utf-8", errors="replace") if (root / rel).exists() else ""
        marker_results[rel] = {m: m in text for m in markers}
    ok = not missing and all(all(v.values()) for v in marker_results.values())
    return {"ok": ok, "missing": missing, "markers": marker_results}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--source-root", default=".")
    ap.add_argument("--live", action="store_true")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=3307)
    ap.add_argument("--json-out")
    args = ap.parse_args()
    root = pathlib.Path(args.source_root).resolve()
    result = {"suite": "mysql-client-compat-v62", "source": source_smoke(root), "live": None}
    if args.live:
        try:
            result["live"] = live_smoke(args.host, args.port)
        except Exception as exc:
            result["live"] = {"ok": False, "error": str(exc)}
    result["ok"] = bool(result["source"]["ok"] and (not args.live or result["live"].get("ok")))
    text = json.dumps(result, indent=2, sort_keys=True)
    print(text)
    if args.json_out:
        pathlib.Path(args.json_out).parent.mkdir(parents=True, exist_ok=True)
        pathlib.Path(args.json_out).write_text(text + "\n", encoding="utf-8")
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
