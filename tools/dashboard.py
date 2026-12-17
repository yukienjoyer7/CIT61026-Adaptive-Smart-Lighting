#!/usr/bin/env python3
"""
Local live telemetry & MongoDB usage-log dashboard server for
CIT61026 Adaptive Smart Lighting (ESP32-S3: LDR + HC-SR04 + LED PWM).

Usage:
  tools/.venv/bin/python tools/dashboard.py [--port /dev/ttyACM0] [--baud 115200] [--http-port 8080] [--mongo mongodb://127.0.0.1:27017]
"""

import argparse
import collections
from datetime import datetime, timedelta, timezone
import fcntl
import json
import os
import queue
import re
import select
import struct
import termios
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

try:
    from bson import ObjectId
    from pymongo import DESCENDING, MongoClient
    from pymongo.errors import PyMongoError
    HAS_MONGO = True
except ImportError:
    HAS_MONGO = False
    ObjectId = None
    DESCENDING = -1
    MongoClient = None
    PyMongoError = Exception

CSV_FIELDS = [
    "ms", "mode", "light_adc", "ambient", "dist_cm", "presence",
    "motion_rate", "timeout_s", "lamp", "duty_pct",
    "energy_s", "mqtt", "queue",
]

TTL_TELEMETRY_DAYS = 7
TTL_SESSIONS_DAYS = 90
AMB_OFF_MIN = 2900
WIB = timezone(timedelta(hours=7))


def fmt_wib(dt) -> str:
    if isinstance(dt, datetime):
        if dt.tzinfo is None:
            dt = dt.replace(tzinfo=timezone.utc)
        return dt.astimezone(WIB).strftime("%Y-%m-%d %H:%M:%S WIB")
    return str(dt or "")

RE_ACT = re.compile(r"energy_proxy_s=([0-9.]+)\s+activation=(\d+)")
RE_MSG = re.compile(
    r"pesan edge=(\d+)\s+terkirim=(\d+)\s+dibuang=(\d+)\s+antre=(\d+)\s*\|\s*pembanding naif 1 Hz=(\d+)"
)
RE_DIST_DIM = re.compile(r"(?:RPC )?distance_dimming -> (ON|OFF)")


class MongoStore:
    def __init__(self, uri: str, db_name: str = "smart_lighting"):
        self.uri = uri
        self.db_name = db_name
        self.connected = False
        self.error = ""
        self.client = None
        self.db = None
        self.telemetry = None
        self.sessions = None
        self._connect()

    def _connect(self):
        if not HAS_MONGO:
            self.error = "pymongo not installed (run with tools/.venv/bin/python)"
            return
        try:
            self.client = MongoClient(self.uri, serverSelectionTimeoutMS=2000)
            self.client.admin.command("ping")
            self.db = self.client[self.db_name]
            self.telemetry = self.db["telemetry_samples"]
            self.sessions = self.db["usage_sessions"]
            # Real MongoDB TTL retention policies
            self.telemetry.create_index(
                "recorded_at",
                expireAfterSeconds=TTL_TELEMETRY_DAYS * 86400,
                name="ttl_telemetry_7d",
            )
            self.sessions.create_index(
                "ended_at",
                expireAfterSeconds=TTL_SESSIONS_DAYS * 86400,
                name="ttl_sessions_90d",
            )
            self.sessions.create_index([("ended_at", DESCENDING)], name="idx_sessions_recent")
            self.connected = True
            self.error = ""
        except Exception as exc:
            self.connected = False
            self.error = str(exc)

    def insert_sample(self, sample: dict):
        if not self.connected:
            return
        try:
            doc = dict(sample)
            now_utc = datetime.now(timezone.utc)
            doc["recorded_at"] = now_utc
            doc["recorded_wib"] = fmt_wib(now_utc)
            self.telemetry.insert_one(doc)
        except PyMongoError as exc:
            self.error = str(exc)

    def insert_session(self, session: dict) -> str | None:
        if not self.connected:
            return None
        try:
            res = self.sessions.insert_one(session)
            return str(res.inserted_id)
        except PyMongoError as exc:
            self.error = str(exc)
            return None

    def get_usage_payload(self, mode_filter: str = "all", limit: int = 50, active_session: dict | None = None) -> dict:
        if not self.connected:
            return {
                "mongo": {
                    "connected": False,
                    "db": self.db_name,
                    "error": self.error,
                    "telemetry_count": 0,
                    "session_count": 0,
                    "ttl_telemetry_days": TTL_TELEMETRY_DAYS,
                    "ttl_sessions_days": TTL_SESSIONS_DAYS,
                },
                "summary": {
                    "total_sessions": 0,
                    "total_duration_s": 0.0,
                    "total_energy_s": 0.0,
                    "avg_duty_pct": 0.0,
                    "avg_saved_pct": 0.0,
                    "adaptive_sessions": 0,
                    "baseline_sessions": 0,
                },
                "sessions": [],
                "active_session": active_session,
            }
        try:
            query = {}
            if mode_filter in ("adaptive", "baseline"):
                query["mode"] = mode_filter

            docs = list(self.sessions.find(query).sort("ended_at", DESCENDING).limit(limit))
            all_docs = list(self.sessions.find({}))
            total_dur = sum(float(d.get("duration_s", 0.0)) for d in all_docs)
            total_eng = sum(float(d.get("energy_proxy_s", 0.0)) for d in all_docs)
            avg_duty = (total_eng / total_dur * 100.0) if total_dur > 0 else 0.0
            avg_saved = max(0.0, 100.0 - avg_duty) if total_dur > 0 else 0.0

            serialized = []
            for d in docs:
                serialized.append({
                    "id": str(d["_id"]),
                    "started_at": fmt_wib(d.get("started_at")),
                    "ended_at": fmt_wib(d.get("ended_at")),
                    "duration_s": round(float(d.get("duration_s", 0.0)), 1),
                    "mode": d.get("mode", "adaptive"),
                    "avg_duty_pct": round(float(d.get("avg_duty_pct", 0.0)), 1),
                    "avg_ambient": int(d.get("avg_ambient", 0)),
                    "energy_proxy_s": round(float(d.get("energy_proxy_s", 0.0)), 1),
                    "saved_pct": round(float(d.get("saved_pct", 0.0)), 1),
                    "off_reason": d.get("off_reason", "seat_vacant"),
                    "note": d.get("note", ""),
                })

            return {
                "mongo": {
                    "connected": True,
                    "db": self.db_name,
                    "error": "",
                    "telemetry_count": self.telemetry.estimated_document_count(),
                    "session_count": len(all_docs),
                    "ttl_telemetry_days": TTL_TELEMETRY_DAYS,
                    "ttl_sessions_days": TTL_SESSIONS_DAYS,
                },
                "summary": {
                    "total_sessions": len(all_docs),
                    "total_duration_s": round(total_dur, 1),
                    "total_energy_s": round(total_eng, 1),
                    "avg_duty_pct": round(avg_duty, 1),
                    "avg_saved_pct": round(avg_saved, 1),
                    "adaptive_sessions": sum(1 for d in all_docs if d.get("mode") == "adaptive"),
                    "baseline_sessions": sum(1 for d in all_docs if d.get("mode") == "baseline"),
                },
                "sessions": serialized,
                "active_session": active_session,
            }
        except PyMongoError as exc:
            self.error = str(exc)
            return {
                "mongo": {"connected": False, "db": self.db_name, "error": self.error,
                          "telemetry_count": 0, "session_count": 0,
                          "ttl_telemetry_days": TTL_TELEMETRY_DAYS, "ttl_sessions_days": TTL_SESSIONS_DAYS},
                "summary": {"total_sessions": 0, "total_duration_s": 0.0, "total_energy_s": 0.0,
                            "avg_duty_pct": 0.0, "avg_saved_pct": 0.0, "adaptive_sessions": 0, "baseline_sessions": 0},
                "sessions": [],
                "active_session": active_session,
            }

    def update_note(self, sid: str, note: str) -> tuple[bool, str]:
        if not self.connected:
            return False, "MongoDB not connected"
        try:
            res = self.sessions.update_one({"_id": ObjectId(sid)}, {"$set": {"note": note[:120]}})
            if res.matched_count == 0:
                return False, "Session not found"
            return True, "Note updated"
        except Exception as exc:
            return False, str(exc)

    def delete_session(self, sid: str) -> tuple[bool, str]:
        if not self.connected:
            return False, "MongoDB not connected"
        try:
            res = self.sessions.delete_one({"_id": ObjectId(sid)})
            if res.deleted_count == 0:
                return False, "Session not found"
            return True, "Session deleted"
        except Exception as exc:
            return False, str(exc)

    def purge_data(self, scope: str) -> tuple[bool, str]:
        if not self.connected:
            return False, "MongoDB not connected"
        try:
            if scope == "telemetry":
                r = self.telemetry.delete_many({})
                return True, f"Cleared {r.deleted_count} raw telemetry samples"
            if scope == "sessions":
                r = self.sessions.delete_many({})
                return True, f"Cleared {r.deleted_count} usage sessions"
            return False, "Invalid purge scope"
        except PyMongoError as exc:
            return False, str(exc)

    def export_sessions_csv(self) -> str:
        payload = self.get_usage_payload("all", limit=5000)
        cols = ["started_at", "ended_at", "duration_s", "mode", "avg_duty_pct", "avg_ambient", "energy_proxy_s", "saved_pct", "off_reason", "note"]
        lines = [",".join(cols)]
        for s in payload["sessions"]:
            row = []
            for c in cols:
                val = str(s.get(c, "")).replace('"', '""')
                row.append(f'"{val}"' if ("," in val or '"' in val) else val)
            lines.append(",".join(row))
        return "\n".join(lines) + "\n"


class SerialHub:
    def __init__(self, port: str, baud: int, store: MongoStore, max_history: int = 3600):
        self.port = port
        self.baud = baud
        self.store = store
        self.fd = None
        self.lock = threading.Lock()
        self.running = True
        self.reconnect_flag = threading.Event()
        self.connected = False
        self.last_error = ""
        self.last_sample_ts = 0.0
        self.dist_dim_enabled = True

        self.history = collections.deque(maxlen=max_history)
        self.raw_logs = collections.deque(maxlen=150)
        self.status_extra = {
            "activation_count": None,
            "msgs_edge": None,
            "msgs_sent": None,
            "msgs_dropped": None,
            "msgs_queue": None,
            "msgs_naive_1hz": None,
        }
        self._active_session = None
        self.subscribers = set()
        self.sub_lock = threading.Lock()
        self._last_status_poll = 0.0

    def start(self):
        t = threading.Thread(target=self._reader_loop, daemon=True)
        t.start()

    def subscribe(self):
        q = queue.Queue(maxsize=128)
        with self.sub_lock:
            self.subscribers.add(q)
        return q

    def unsubscribe(self, q):
        with self.sub_lock:
            self.subscribers.discard(q)

    def _broadcast(self, event_type: str, payload: dict):
        msg = f"event: {event_type}\ndata: {json.dumps(payload)}\n\n".encode("utf-8")
        dead = []
        with self.sub_lock:
            for q in self.subscribers:
                try:
                    q.put_nowait(msg)
                except queue.Full:
                    dead.append(q)
            for q in dead:
                self.subscribers.discard(q)

    def _open_serial(self):
        fd = os.open(self.port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attrs = termios.tcgetattr(fd)
        baud_const = getattr(termios, f"B{self.baud}", termios.B115200)
        attrs[0] = 0
        attrs[1] = 0
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attrs[3] = 0
        attrs[4] = baud_const
        attrs[5] = baud_const
        termios.tcsetattr(fd, termios.TCSANOW, attrs)

        TIOCMGET, TIOCMSET, TIOCM_DTR, TIOCM_RTS = 0x5415, 0x5418, 0x002, 0x004
        m = struct.unpack("I", fcntl.ioctl(fd, TIOCMGET, struct.pack("I", 0)))[0]
        m &= ~(TIOCM_DTR | TIOCM_RTS)
        fcntl.ioctl(fd, TIOCMSET, struct.pack("I", m))
        return fd

    def _close_serial(self):
        with self.lock:
            if self.fd is not None:
                try:
                    os.close(self.fd)
                except OSError:
                    pass
                self.fd = None
        if self.connected:
            self.connected = False
            self._broadcast("state", self.get_state())

    def request_reconnect(self, new_port: str | None = None):
        if new_port:
            self.port = new_port.strip()
        self.reconnect_flag.set()

    def send_char(self, ch: str) -> tuple[bool, str]:
        if ch not in ("a", "b", "d", "r", "s"):
            return False, "Unsupported command"
        with self.lock:
            if self.fd is None or not self.connected:
                return False, "Serial port is not connected"
            try:
                os.write(self.fd, ch.encode("ascii"))
                return True, f"Sent '{ch}'"
            except OSError as exc:
                self.last_error = str(exc)
                return False, str(exc)

    def get_active_session_view(self) -> dict | None:
        s = self._active_session
        if not s:
            return None
        dur = max(1.0, time.time() - s["start_ts"])
        avg_duty = s["duty_sum"] / max(1, s["count"])
        return {
            "started_at": s["started_at"].isoformat(),
            "duration_s": round(dur, 1),
            "mode": s["mode"],
            "avg_duty_pct": round(avg_duty, 1),
            "saved_pct": round(max(0.0, 100.0 - avg_duty), 1),
        }

    def get_state(self) -> dict:
        return {
            "connected": self.connected,
            "port": self.port,
            "baud": self.baud,
            "error": self.last_error,
            "samples": len(self.history),
            "dist_dim_enabled": self.dist_dim_enabled,
            "status_extra": self.status_extra,
        }

    def get_snapshot(self) -> dict:
        return {
            "state": self.get_state(),
            "history": list(self.history)[-180:],
            "logs": list(self.raw_logs)[-40:],
        }

    def export_csv(self) -> str:
        lines = ["wall_time," + ",".join(CSV_FIELDS)]
        for row in list(self.history):
            vals = [row.get("wall_time", "")] + [str(row.get(k, "")) for k in CSV_FIELDS]
            lines.append(",".join(vals))
        return "\n".join(lines) + "\n"

    def _track_session(self, sample: dict):
        is_lit = sample["lamp"] in ("ON", "DIM")
        now_dt = datetime.now(timezone.utc)
        now_ts = sample["ts"]

        if is_lit:
            if self._active_session is None:
                self._active_session = {
                    "started_at": now_dt,
                    "start_ts": now_ts,
                    "mode": sample["mode"],
                    "duty_sum": sample["duty_pct"],
                    "amb_sum": sample["ambient"],
                    "count": 1,
                    "start_energy": sample["energy_s"],
                }
            else:
                s = self._active_session
                s["mode"] = sample["mode"]
                s["duty_sum"] += sample["duty_pct"]
                s["amb_sum"] += sample["ambient"]
                s["count"] += 1
        elif self._active_session is not None:
            s = self._active_session
            self._active_session = None
            dur = max(1.0, now_ts - s["start_ts"])
            avg_duty = s["duty_sum"] / max(1, s["count"])
            avg_amb = s["amb_sum"] / max(1, s["count"])
            energy_delta = max(0.0, sample["energy_s"] - s["start_energy"])
            if energy_delta == 0.0:
                energy_delta = dur * (avg_duty / 100.0)
            saved_pct = max(0.0, 100.0 - avg_duty)
            off_reason = "bright_room" if sample["ambient"] >= AMB_OFF_MIN else "seat_vacant"
            doc = {
                "started_at": s["started_at"],
                "ended_at": now_dt,
                "started_wib": fmt_wib(s["started_at"]),
                "ended_wib": fmt_wib(now_dt),
                "duration_s": round(dur, 1),
                "mode": s["mode"],
                "avg_duty_pct": round(avg_duty, 1),
                "avg_ambient": int(round(avg_amb)),
                "energy_proxy_s": round(energy_delta, 1),
                "saved_pct": round(saved_pct, 1),
                "off_reason": off_reason,
                "note": "",
            }
            self.store.insert_session(doc)
            self._broadcast("usage_updated", {"reason": "session_closed"})

    def _parse_line(self, line: str):
        line = line.strip()
        if not line:
            return
        wall = datetime.now(WIB).strftime("%H:%M:%S WIB")
        self.raw_logs.append({"t": wall, "line": line})
        self._broadcast("log", {"t": wall, "line": line})

        if line.startswith("#"):
            m_dd = RE_DIST_DIM.search(line)
            if m_dd:
                self.dist_dim_enabled = (m_dd.group(1) == "ON")
                self._broadcast("state", self.get_state())
            m_act = RE_ACT.search(line)
            if m_act:
                self.status_extra["activation_count"] = int(m_act.group(2))
                self._broadcast("extra", self.status_extra)
            m_msg = RE_MSG.search(line)
            if m_msg:
                self.status_extra["msgs_edge"] = int(m_msg.group(1))
                self.status_extra["msgs_sent"] = int(m_msg.group(2))
                self.status_extra["msgs_dropped"] = int(m_msg.group(3))
                self.status_extra["msgs_queue"] = int(m_msg.group(4))
                self.status_extra["msgs_naive_1hz"] = int(m_msg.group(5))
                self._broadcast("extra", self.status_extra)
            return

        if line.startswith("ms,mode,"):
            return

        parts = line.split(",")
        if len(parts) != len(CSV_FIELDS):
            return
        try:
            sample = {
                "wall_time": wall,
                "ts": time.time(),
                "ms": int(parts[0]),
                "mode": parts[1],
                "light_adc": int(parts[2]),
                "ambient": int(parts[3]),
                "dist_cm": float(parts[4]),
                "presence": int(parts[5]),
                "motion_rate": float(parts[6]),
                "timeout_s": int(parts[7]),
                "lamp": parts[8],
                "duty_pct": float(parts[9]),
                "energy_s": float(parts[10]),
                "mqtt": int(parts[11]),
                "queue": int(parts[12]),
            }
        except ValueError:
            return

        self.last_sample_ts = sample["ts"]
        self.history.append(sample)
        self.store.insert_sample(sample)
        self._track_session(sample)
        self._broadcast("sample", sample)

    def _reader_loop(self):
        buf = b""
        while self.running:
            if self.reconnect_flag.is_set():
                self.reconnect_flag.clear()
                self._close_serial()
                buf = b""

            if self.fd is None:
                try:
                    fd = self._open_serial()
                    with self.lock:
                        self.fd = fd
                    self.connected = True
                    self.last_error = ""
                    self._last_status_poll = 0.0
                    self._broadcast("state", self.get_state())
                except OSError as exc:
                    self.connected = False
                    self.last_error = f"Cannot open {self.port}: {exc}"
                    self._broadcast("state", self.get_state())
                    time.sleep(2.0)
                    continue

            try:
                now = time.time()
                if now - self._last_status_poll >= 10.0 and self.last_sample_ts > 0:
                    self._last_status_poll = now
                    self.send_char("s")

                r, _, _ = select.select([self.fd], [], [], 0.25)
                if not r:
                    continue
                chunk = os.read(self.fd, 1024)
                if not chunk:
                    raise OSError("Device disconnected")
                buf += chunk
                while b"\n" in buf:
                    raw_line, buf = buf.split(b"\n", 1)
                    text = raw_line.decode("utf-8", errors="replace")
                    self._parse_line(text)
            except OSError as exc:
                self.last_error = f"Serial read error: {exc}"
                self._close_serial()
                buf = b""
                time.sleep(1.5)


def make_handler(hub: SerialHub, store: MongoStore, html_path: Path):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def _send_json(self, code: int, data: dict):
            body = json.dumps(data).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _read_json(self) -> dict | None:
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length) if length > 0 else b"{}"
            try:
                return json.loads(raw.decode("utf-8") or "{}")
            except json.JSONDecodeError:
                return None

        def do_GET(self):
            parsed = urlparse(self.path)
            path = parsed.path

            if path == "/":
                body = html_path.read_bytes()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
                return

            if path == "/api/snapshot":
                self._send_json(200, hub.get_snapshot())
                return

            if path == "/api/usage":
                qs = parse_qs(parsed.query)
                mode = (qs.get("mode") or ["all"])[0]
                limit = int((qs.get("limit") or ["50"])[0])
                self._send_json(200, store.get_usage_payload(mode, min(200, max(1, limit)), hub.get_active_session_view()))
                return

            if path == "/api/export.csv":
                csv_bytes = hub.export_csv().encode("utf-8")
                fname = time.strftime("smart-lighting-raw-%Y%m%d-%H%M%S.csv")
                self.send_response(200)
                self.send_header("Content-Type", "text/csv; charset=utf-8")
                self.send_header("Content-Disposition", f'attachment; filename="{fname}"')
                self.send_header("Content-Length", str(len(csv_bytes)))
                self.end_headers()
                self.wfile.write(csv_bytes)
                return

            if path == "/api/export/sessions.csv":
                csv_bytes = store.export_sessions_csv().encode("utf-8")
                fname = time.strftime("smart-lighting-sessions-%Y%m%d-%H%M%S.csv")
                self.send_response(200)
                self.send_header("Content-Type", "text/csv; charset=utf-8")
                self.send_header("Content-Disposition", f'attachment; filename="{fname}"')
                self.send_header("Content-Length", str(len(csv_bytes)))
                self.end_headers()
                self.wfile.write(csv_bytes)
                return

            if path == "/api/export/sessions.json":
                payload = store.get_usage_payload("all", limit=5000, active_session=hub.get_active_session_view())
                data_bytes = json.dumps(payload, indent=2).encode("utf-8")
                fname = time.strftime("smart-lighting-sessions-%Y%m%d-%H%M%S.json")
                self.send_response(200)
                self.send_header("Content-Type", "application/json; charset=utf-8")
                self.send_header("Content-Disposition", f'attachment; filename="{fname}"')
                self.send_header("Content-Length", str(len(data_bytes)))
                self.end_headers()
                self.wfile.write(data_bytes)
                return

            if path == "/api/stream":
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Connection", "keep-alive")
                self.end_headers()
                q = hub.subscribe()
                try:
                    init = f"event: snapshot\ndata: {json.dumps(hub.get_snapshot())}\n\n".encode("utf-8")
                    self.wfile.write(init)
                    self.wfile.flush()
                    while True:
                        try:
                            msg = q.get(timeout=15.0)
                            self.wfile.write(msg)
                            self.wfile.flush()
                        except queue.Empty:
                            self.wfile.write(b": keepalive\n\n")
                            self.wfile.flush()
                except (BrokenPipeError, ConnectionResetError, OSError):
                    pass
                finally:
                    hub.unsubscribe(q)
                return

            self.send_error(404, "Not found")

        def do_POST(self):
            body = self._read_json()
            if body is None:
                self._send_json(400, {"ok": False, "message": "Invalid JSON"})
                return

            if self.path == "/api/cmd":
                ch = str(body.get("cmd", ""))
                ok, msg = hub.send_char(ch)
                if ok and ch == "r":
                    time.sleep(0.15)
                    hub.send_char("s")
                self._send_json(200 if ok else 409, {"ok": ok, "message": msg})
                return

            if self.path == "/api/reconnect":
                new_port = body.get("port")
                hub.request_reconnect(new_port if isinstance(new_port, str) and new_port.strip() else None)
                self._send_json(200, {"ok": True, "port": hub.port})
                return

            if self.path == "/api/sessions/purge":
                scope = str(body.get("scope", ""))
                ok, msg = store.purge_data(scope)
                if ok:
                    hub._broadcast("usage_updated", {"reason": f"purged_{scope}"})
                self._send_json(200 if ok else 400, {"ok": ok, "message": msg})
                return

            self.send_error(404, "Not found")

        def do_PATCH(self):
            if self.path.startswith("/api/sessions/"):
                sid = self.path[len("/api/sessions/"):]
                body = self._read_json()
                if body is None:
                    self._send_json(400, {"ok": False, "message": "Invalid JSON"})
                    return
                ok, msg = store.update_note(sid, str(body.get("note", "")))
                self._send_json(200 if ok else 400, {"ok": ok, "message": msg})
                return
            self.send_error(404, "Not found")

        def do_DELETE(self):
            if self.path.startswith("/api/sessions/"):
                sid = self.path[len("/api/sessions/"):]
                ok, msg = store.delete_session(sid)
                if ok:
                    hub._broadcast("usage_updated", {"reason": "deleted"})
                self._send_json(200 if ok else 400, {"ok": ok, "message": msg})
                return
            self.send_error(404, "Not found")

    return Handler


def main():
    parser = argparse.ArgumentParser(description="ESP32-S3 Smart Lighting local dashboard + MongoDB usage log")
    parser.add_argument("--port", default="/dev/ttyACM0", help="Serial port (default: /dev/ttyACM0)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    parser.add_argument("--http-port", type=int, default=8080, help="HTTP port (default: 8080)")
    parser.add_argument("--mongo", default="mongodb://127.0.0.1:27017", help="MongoDB URI")
    args = parser.parse_args()

    html_path = Path(__file__).resolve().parent / "dashboard.html"
    store = MongoStore(args.mongo)
    hub = SerialHub(args.port, args.baud, store)
    hub.start()

    server = ThreadingHTTPServer(("127.0.0.1", args.http_port), make_handler(hub, store, html_path))
    mongo_status = f"connected ({store.db_name})" if store.connected else f"offline ({store.error})"
    print(f"Smart Lighting dashboard running at http://127.0.0.1:{args.http_port} (serial: {args.port} @ {args.baud}, mongo: {mongo_status})", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        hub.running = False
        hub._close_serial()
        server.server_close()


if __name__ == "__main__":
    main()
