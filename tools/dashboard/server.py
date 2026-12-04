"""Dashboard server: analyzer (serial) + ECU simulator (Pi, TCP) -> browser (HTTP + Server-Sent Events).

    python server.py [--com COM10] [--pi fe80::2ecf:67ff:fed2:98b4%12] [--http 8080]
    python server.py --demo        (no hardware: the whole bench simulated on the PC)

Open http://127.0.0.1:8080. Only the standard library and pyserial are used.
"""
import argparse
import collections
import json
import os
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "pi"))
from ecusim import messages as msgs  # noqa: E402  (shared message catalogue)
from compare import Comparator  # noqa: E402
from narrate import command_text, pi_log_text  # noqa: E402
from stm_protocol import AnalyzerState, LineSplitter, parse  # noqa: E402

SNAPSHOT_S = 0.2
TRACE = os.environ.get("DASH_TRACE")  # file name: log every truth/analyzer line with its time (diagnosis)
_trace = open(TRACE, "a", encoding="utf-8") if TRACE else None


def trace(*parts):
    if _trace:
        _trace.write(f"{time.monotonic():.4f} " + " ".join(str(p) for p in parts) + "\n")
        _trace.flush()
STATIC = {"/": ("index.html", "text/html"), "/app.js": ("app.js", "text/javascript"),
          "/style.css": ("style.css", "text/css")}


def describe(can_id, data_hex):
    """Message name and a short text of its signals, for the frame lists."""
    try:
        name, sender, values = msgs.decode(can_id, bytes.fromhex(data_hex))
    except ValueError:
        return "?", ""
    values.pop("alive", None)
    return name, " ".join(f"{k}={v:g}" if isinstance(v, float) else f"{k}={v}" for k, v in values.items())


class Rate:
    """Frames per second, refreshed every second."""

    def __init__(self):
        self.count, self.mark_count, self.mark_t, self.fps = 0, 0, time.monotonic(), 0.0

    def update(self, now):
        if now - self.mark_t >= 1.0:
            self.fps = (self.count - self.mark_count) / (now - self.mark_t)
            self.mark_count, self.mark_t = self.count, now


class Hub:
    """Everything the page shows; fed by the serial and Pi threads."""

    def __init__(self):
        self.lock = threading.Lock()
        self.analyzer = AnalyzerState()
        self.comp = Comparator()
        self.pi_state = None
        self.pi_log = collections.deque(maxlen=30)
        self.user_log = collections.deque(maxlen=30)
        self.serial_ok = False
        self.pi_ok = False
        self.bad_lines = 0
        self.synced = False
        self.recent_seen = collections.deque(maxlen=25)
        self.recent_truth = collections.deque(maxlen=25)
        self.seen_rate, self.truth_rate = Rate(), Rate()
        self.pi_send = None
        self.demo = False

    def on_line(self, line):
        ev = parse(line)
        now = time.monotonic()
        trace("STM", line)
        with self.lock:
            if ev is None:
                if self.synced:  # before the first valid line, a cut line is only a late start
                    self.bad_lines += 1
                return
            self.synced = True
            self.analyzer.apply(ev, time.time())
            if ev["k"] == "F" and not ev["rtr"]:
                self.comp.seen(ev["id"], ev["data"], now)
                self.seen_rate.count += 1
                self.recent_seen.append((ev["t_us"], ev["id"], ev["data"]))

    def on_pi(self, obj):
        now = time.monotonic()
        with self.lock:
            if obj.get("type") == "tx":
                locked = self.analyzer.locked()
                trace("PI", obj["f"])
                for can_id, data in obj["f"]:
                    self.comp.truth(can_id, data, now, locked)
                    self.truth_rate.count += 1
                    self.recent_truth.append((time.time(), can_id, data))
            elif obj.get("type") == "state":
                self.pi_state = obj
            elif obj.get("type") == "log":
                trace("PILOG", obj.get("msg"))
                self.pi_log.append([time.time(), pi_log_text(obj.get("msg", ""))])

    def snapshot(self):
        now = time.monotonic()
        with self.lock:
            self.comp.expire(now)
            self.seen_rate.update(now)
            self.truth_rate.update(now)
            stats = self.comp.stats()
            ids = []
            for can_id, row in sorted(stats["ids"].items()):
                if not (row["truth"] or row["seen"] or row["pending"]):
                    continue  # nothing since the last reset: an ID no longer on the bus
                name, _ = describe(can_id, row["last_truth"] or row["last_seen"] or "")
                ids.append(dict(row, id=f"{can_id:03X}", name=name))
            frames = lambda q: [  # noqa: E731
                {"t": t, "id": f"{i:03X}", "data": d, "name": describe(i, d)[0], "text": describe(i, d)[1]}
                for t, i, d in reversed(q)]
            return {"links": {"serial": self.serial_ok, "pi": self.pi_ok, "bad_lines": self.bad_lines,
                              "demo": self.demo},
                    "analyzer": self.analyzer.snapshot(), "pi": self.pi_state, "pi_log": list(self.pi_log),
                    "story": self._story(),
                    "compare": {"total": stats["total"], "ids": ids,
                                "losses": [dict(e, id=f"{e['id']:03X}", age=round(now - e["t"], 1))
                                           for e in reversed(self.comp.recent_losses())]},
                    "fps": {"seen": round(self.seen_rate.fps), "truth": round(self.truth_rate.fps)},
                    "seen": frames(self.recent_seen), "truth": frames(self.recent_truth)}

    def _story(self):
        """Analyzer events, Pi messages and the user's actions, newest first: [time, text, kind]."""
        items = [[t, text, "lock" if "locked at" in text else "analyzer"] for t, text in self.analyzer.events]
        items += [[t, text, "pi"] for t, text in self.pi_log]
        items += [[t, text, kind] for t, text, kind in self.user_log]
        return sorted(items, key=lambda e: e[0], reverse=True)[:8]

    def command(self, cmd):
        text = command_text(cmd)
        if text:
            with self.lock:
                kind = "fault" if cmd.get("cmd") == "fault" and cmd.get("on") else "user"
                self.user_log.append([time.time(), text, kind])
        if cmd.get("cmd") == "reset_compare":
            with self.lock:
                self.comp.reset()
            return True
        if self.pi_send is None:
            return False
        return self.pi_send(cmd)


def serial_thread(hub, port, baud):
    while True:
        try:
            with serial.Serial(port, baud, timeout=0.05) as s:
                if hasattr(s, "set_buffer_size"):  # Windows: the driver keeps only 4 kB by default
                    s.set_buffer_size(rx_size=1 << 20)
                s.reset_input_buffer()
                hub.synced = False  # the first line may be cut: not counted as bad
                hub.serial_ok = True
                lines = LineSplitter()
                while True:
                    # Everything waiting at once (at least 1 byte, or the timeout): see LineSplitter.
                    for line in lines.feed(s.read(max(1, s.in_waiting))):
                        hub.on_line(line)
        except (serial.SerialException, OSError):
            hub.serial_ok = False
            time.sleep(1.0)


def pi_thread(hub, host, port):
    while True:
        try:
            sock = socket.create_connection((host, port), timeout=3)
            sock.settimeout(None)
            send_lock = threading.Lock()

            def send(cmd):
                try:
                    with send_lock:
                        sock.sendall((json.dumps(cmd) + "\n").encode())
                    return True
                except OSError:
                    return False

            hub.pi_send, hub.pi_ok = send, True
            for line in sock.makefile("r", encoding="utf-8"):
                try:
                    hub.on_pi(json.loads(line))
                except ValueError:
                    pass
        except OSError:
            pass
        hub.pi_ok, hub.pi_send = False, None
        time.sleep(1.0)


def demo_thread(hub):
    from demo import DemoBench
    bench = DemoBench(hub.on_line, hub.on_pi)
    lock = threading.Lock()

    def send(cmd):
        with lock:
            return bench.command(cmd)

    hub.demo, hub.serial_ok, hub.pi_ok, hub.pi_send = True, True, True, send
    while True:
        with lock:
            bench.step(time.monotonic())
        time.sleep(0.005)


def make_handler(hub):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            if self.path == "/events":
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Cache-Control", "no-cache")
                self.end_headers()
                try:
                    while True:
                        self.wfile.write(b"data: " + json.dumps(hub.snapshot()).encode() + b"\n\n")
                        self.wfile.flush()
                        time.sleep(SNAPSHOT_S)
                except OSError:
                    return
            if self.path not in STATIC:
                self.send_error(404)
                return
            name, ctype = STATIC[self.path]
            with open(os.path.join(HERE, "static", name), "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", ctype + "; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            if self.path != "/api/cmd":
                self.send_error(404)
                return
            try:
                cmd = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))))
                ok = hub.command(cmd)
            except ValueError:
                ok = False
            body = json.dumps({"ok": ok}).encode()
            self.send_response(200 if ok else 503)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    return Handler


def main():
    ap = argparse.ArgumentParser(description="CAN analyzer dashboard")
    ap.add_argument("--com", default="COM10")
    ap.add_argument("--baud", type=int, default=2000000)
    ap.add_argument("--pi", default="fe80::2ecf:67ff:fed2:98b4%12")
    ap.add_argument("--pi-port", type=int, default=5555)
    ap.add_argument("--http", type=int, default=8080)
    ap.add_argument("--demo", action="store_true", help="simulate the analyzer and the Pi on this PC")
    args = ap.parse_args()

    hub = Hub()
    if args.demo:
        threading.Thread(target=demo_thread, args=(hub,), daemon=True).start()
    else:
        threading.Thread(target=serial_thread, args=(hub, args.com, args.baud), daemon=True).start()
        threading.Thread(target=pi_thread, args=(hub, args.pi, args.pi_port), daemon=True).start()
    server = ThreadingHTTPServer(("127.0.0.1", args.http), make_handler(hub))
    server.daemon_threads = True
    source = "DEMO, no hardware" if args.demo else f"analyzer {args.com}, Pi {args.pi}"
    print(f"dashboard on http://127.0.0.1:{args.http}  ({source})", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
