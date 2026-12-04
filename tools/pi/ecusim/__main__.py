"""ECU network simulator on the Pi: runs the model on can0 and serves the dashboard over TCP.

    sudo python3 -m ecusim [--iface can0] [--port 5555] [--bitrate 500000]

Root is needed to change the bit rate (ip link). Protocol on TCP, one JSON object per line:
  Pi -> PC  {"type":"tx","f":[[id,"hex"],...]}   frames really transmitted (echo), every 20 ms
            {"type":"state", ...}                  model snapshot, bit rate, counters, every 200 ms
            {"type":"log","msg":...}
  PC -> Pi  {"cmd":"bitrate","value":500000}  (0 = bus off)
            {"cmd":"input","key":"ignition","value":1}
            {"cmd":"fault","kind":"silent","ecu":"ABS","on":true}
"""
import argparse
import errno
import json
import os
import select
import socket
import struct
import subprocess
import time

from .iplink import actual_bitrate, check_rate
from .model import Network

CAN_FMT = "=IB3x8s"
CAN_EFF_FLAG = 0x80000000
CAN_RTR_FLAG = 0x40000000
CAN_ERR_FLAG = 0x20000000
TX_BATCH_S = 0.020
STATE_S = 0.200
TICK_S = 0.002


class CanBus:
    def __init__(self, iface):
        self.iface = iface
        self.sock = None
        self.bitrate = 0
        self.actual = 0       # rate the chip really runs (nearest it can make to self.bitrate)
        self.tx_ok = 0
        self.tx_dropped = 0   # TX queue full: the frame never reached the controller
        self.echoed = 0
        self.lost = 0         # accepted by the socket but flushed when the interface went down
        self.last_echo = None

    def open(self):
        if self.sock:
            self.sock.close()
        s = socket.socket(socket.AF_CAN, socket.SOCK_RAW, socket.CAN_RAW)
        s.setsockopt(socket.SOL_CAN_RAW, socket.CAN_RAW_RECV_OWN_MSGS, 1)  # echo = bus truth
        s.bind((self.iface,))
        s.setblocking(False)
        self.sock = s

    def set_bitrate(self, rate):
        """Restart the interface at rate (0 = leave it down: bus off).

        Returns (error text or None, echoes read from the old socket). Echoes still waiting in the
        old socket are frames that really went on the bus: they are returned, never thrown away."""
        def ip(*args):
            r = subprocess.run(["ip", "link", "set", self.iface, *args], capture_output=True, text=True)
            return r.stderr.strip() if r.returncode else None
        bad = check_rate(rate)
        if bad:
            return bad, []
        # Let the frames already queued finish first: a frame on the wire when the interface
        # goes down reaches the other nodes but its echo is lost, so the truth would miss it.
        pending = self.drain()
        err = ip("down")
        pending += self.read_echoes()
        self.lost += self.tx_ok - self.echoed - self.lost  # never sent: flushed by the down
        if not err and rate:
            err = ip("up", "type", "can", "bitrate", str(rate), "restart-ms", "100") or ip("txqueuelen", "100")
        if err:
            return err, pending
        self.bitrate = rate
        self.actual = 0
        if rate:
            self.open()
            out = subprocess.run(["ip", "-details", "-json", "link", "show", self.iface],
                                 capture_output=True, text=True).stdout
            self.actual = actual_bitrate(out) or rate
        return None, pending

    def drain(self, max_s=0.2):
        """Read echoes until every queued frame has been transmitted, or max_s (bus stuck)."""
        out, end = [], time.monotonic() + max_s
        while self.bitrate and self.tx_ok - self.echoed - self.lost > 0 and time.monotonic() < end:
            out += self.read_echoes()
            time.sleep(0.001)
        return out

    def send(self, can_id, data):
        if not self.bitrate:
            return
        try:
            self.sock.send(struct.pack(CAN_FMT, can_id, len(data), data))
            self.tx_ok += 1
        except OSError as e:
            if e.errno in (errno.ENOBUFS, errno.EAGAIN, errno.ENETDOWN):
                self.tx_dropped += 1
            else:
                raise

    def read_echoes(self):
        out = []
        if not self.sock:
            return out
        while True:
            try:
                raw = self.sock.recv(16)
            except (BlockingIOError, OSError):
                return out
            can_id, dlc, data = struct.unpack(CAN_FMT, raw)
            if can_id & (CAN_ERR_FLAG | CAN_RTR_FLAG):
                continue
            self.echoed += 1
            self.last_echo = (can_id & 0x1FFFFFFF, data[:dlc])
            out.append(self.last_echo)


class Link:
    """One dashboard client at a time over TCP (IPv4/IPv6)."""

    def __init__(self, port):
        self.server = socket.create_server(("::", port), family=socket.AF_INET6, dualstack_ipv6=True)
        self.server.setblocking(False)
        self.client = None
        self.inbuf = b""

    def fds(self):
        return [self.server] + ([self.client] if self.client else [])

    def accept(self):
        c, addr = self.server.accept()
        if self.client:
            self.client.close()
        c.setblocking(False)
        c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.client, self.inbuf = c, b""
        return addr

    def send(self, obj):
        if not self.client:
            return
        try:
            self.client.sendall((json.dumps(obj, separators=(",", ":")) + "\n").encode())
        except OSError:
            self.drop()

    def read_commands(self):
        try:
            chunk = self.client.recv(4096)
        except BlockingIOError:
            return []
        except OSError:
            chunk = b""
        if not chunk:
            self.drop()
            return []
        self.inbuf += chunk
        *lines, self.inbuf = self.inbuf.split(b"\n")
        cmds = []
        for line in lines:
            try:
                cmds.append(json.loads(line))
            except ValueError:
                pass
        return cmds

    def drop(self):
        if self.client:
            self.client.close()
        self.client = None


def handle(cmd, net, bus, link, on_echo):
    try:
        c = cmd.get("cmd")
        if c == "bitrate":
            rate = int(cmd["value"])
            last = bus.last_echo
            err, pending = bus.set_bitrate(rate)
            for can_id, data in pending:
                on_echo(can_id, data)
            msg = err if err else (f"bus at {bus.actual} bit/s" if rate else "bus off")
            if not err and rate and bus.actual != rate:
                msg += f" (you asked {rate}: nearest the chip can make)"
            if last:
                msg += f" (last frame before the change: {last[0]:03X} {last[1].hex().upper()}"
                msg += f", {len(pending)} frame(s) drained before the change)"
            link.send({"type": "log", "msg": msg})
        elif c == "input":
            net.set_input(cmd["key"], cmd["value"])
        elif c == "fault":
            net.set_fault(cmd["kind"], cmd.get("ecu"), cmd["on"])
        else:
            link.send({"type": "log", "msg": f"unknown command {c}"})
    except (KeyError, ValueError, TypeError) as e:
        link.send({"type": "log", "msg": f"bad command {cmd}: {e}"})


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--iface", default="can0")
    ap.add_argument("--port", type=int, default=5555)
    ap.add_argument("--bitrate", type=int, default=500000)
    args = ap.parse_args()
    if os.geteuid() != 0:
        print("warning: not root, bit-rate changes will fail")

    net = Network()
    bus = CanBus(args.iface)
    err, _ = bus.set_bitrate(args.bitrate)
    print(err or f"{args.iface} at {args.bitrate} bit/s", flush=True)
    link = Link(args.port)
    print(f"listening on port {args.port}", flush=True)

    t0 = time.monotonic()
    batch, next_batch, next_state = [], 0.0, 0.0

    def on_echo(can_id, data):
        net.on_bus(can_id, data, time.monotonic() - t0)
        batch.append([can_id, data.hex().upper()])
    while True:
        r, _, _ = select.select(link.fds() + ([bus.sock] if bus.bitrate else []), [], [], TICK_S)
        t = time.monotonic() - t0
        if link.server in r:
            print("dashboard connected", link.accept(), flush=True)
        if link.client and link.client in r:
            for cmd in link.read_commands():
                handle(cmd, net, bus, link, on_echo)
        for can_id, data in net.tick(t):
            bus.send(can_id, data)
        if bus.bitrate:
            for can_id, data in bus.read_echoes():
                on_echo(can_id, data)
        if t >= next_batch:
            next_batch = t + TX_BATCH_S
            if batch:
                link.send({"type": "tx", "f": batch})
                batch = []
        if t >= next_state:
            next_state = t + STATE_S
            state = net.snapshot()
            state.update({"type": "state", "bitrate": bus.bitrate, "bitrate_actual": bus.actual, "tx_ok": bus.tx_ok,
                          "tx_dropped": bus.tx_dropped, "echoed": bus.echoed})
            link.send(state)


if __name__ == "__main__":
    main()
