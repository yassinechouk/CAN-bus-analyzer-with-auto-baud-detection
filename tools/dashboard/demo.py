"""Demo bench: the whole test bench simulated on the PC, for working without hardware.

The real ECU model (tools/pi/ecusim/model.py) runs on a simulated bus, and a stand-in analyzer
answers with the real text protocol (README "Output protocol"), following the behaviour measured
on the bench: first it measures the bit time (M line, then a confirmed lock in milliseconds, any
rate); with no traffic to measure it scans slowest first (QUIET far below the bus rate, REJECT
near it and above it, lock at the bus rate). Once locked, one F line per frame. The dashboard server feeds these lines and the
Pi-like messages into the same Hub as the hardware, so the page cannot tell the difference
(except for the DEMO telltale).

As on the real bench in bench ACK mode, a frame only completes (reaches the other ECUs and the
truth list) while the analyzer is locked: nobody else acknowledges.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "pi"))
from ecusim.iplink import check_rate  # noqa: E402
from ecusim.model import Network  # noqa: E402
from stm_protocol import RATES  # noqa: E402

TICK = 0.005          # simulation step, s
MEASURE_WINDOW_S = 0.3  # edge capture gives up after this with no traffic
EDGES = 256           # edges captured per measurement
QUIET_S = 0.5         # listening window of a candidate with nothing to hear (firmware floor)
REJECT_S = 0.02       # time to the first error at a wrong rate
RETRY_S = 1.0         # after N or X
SILENCE_S = 2.0       # locked with no frame: lock lost
TRAFFIC_AGE = 0.5     # frames this recent count as "traffic on the bus"
FRAME_BITS = 130      # about one 8-byte frame with stuffing and gap
TX_BATCH_S = 0.020
STATE_S = 0.200
HEALTH_S = 1.0


class DemoBench:
    def __init__(self, on_line, on_pi):
        self.on_line, self.on_pi = on_line, on_pi
        self.net = Network()
        self.bitrate = 500000
        self.t = None
        # stand-in analyzer
        self.state = "scan"
        self.idx = 0
        self.step_start = 0.0
        self.scan_start = 0.0
        self.any_reject = False
        self.retry_at = 0.0
        self.locked_rate = None
        self.last_traffic = -1e9
        self.last_frame = -1e9
        self.rx_total = 0
        # Pi side
        self.batch = []
        self.tx_ok = self.tx_dropped = self.echoed = 0
        self.capacity = 0.0
        self.next_batch = self.next_state = self.next_health = 0.0

    # ---- commands, same as the Pi simulator ----
    def command(self, cmd):
        try:
            c = cmd.get("cmd")
            if c == "bitrate":
                rate = int(cmd["value"])
                bad = check_rate(rate)
                if bad:
                    self.on_pi({"type": "log", "msg": bad})
                    return True
                self.bitrate = rate
                self.on_pi({"type": "log", "msg": f"bus at {rate} bit/s" if rate else "bus off"})
            elif c == "input":
                self.net.set_input(cmd["key"], cmd["value"])
            elif c == "fault":
                self.net.set_fault(cmd["kind"], cmd.get("ecu"), cmd["on"])
            else:
                return False
            return True
        except (KeyError, ValueError, TypeError):
            return False

    # ---- time ----
    def step(self, t):
        if self.t is None:
            self.t = t
            self.on_line("B 1.0 BENCH_ACK")
            self._begin_scan(t)
            self.next_health = t + HEALTH_S
            return
        while self.t + TICK <= t + 1e-9:
            self.t += TICK
            self._tick(self.t)

    def _tick(self, t):
        frames = self.net.tick(t)
        if self.bitrate and frames:
            self.last_traffic = t
        self._analyzer(t, bool(self.bitrate and frames))
        if self.state == "locked" and self.bitrate:
            self.capacity = min(self.capacity + self.bitrate / FRAME_BITS * TICK, 50.0)
            frames.sort(key=lambda f: f[0])      # arbitration: the lowest identifier wins
            n = min(len(frames), int(self.capacity))
            self.capacity -= n
            for can_id, data in frames[:n]:
                self._on_wire(can_id, data, t)
            self.tx_dropped += len(frames) - n
        else:
            self.tx_dropped += len(frames)       # never acknowledged: never completes
        if t >= self.next_batch:
            self.next_batch = t + TX_BATCH_S
            if self.batch:
                self.on_pi({"type": "tx", "f": self.batch})
                self.batch = []
        if t >= self.next_state:
            self.next_state = t + STATE_S
            s = self.net.snapshot()
            s.update({"type": "state", "bitrate": self.bitrate, "bitrate_actual": self.bitrate, "tx_ok": self.tx_ok,
                      "tx_dropped": self.tx_dropped, "echoed": self.echoed})
            self.on_pi(s)
        if t >= self.next_health:
            self.next_health += HEALTH_S
            self.on_line(f"H {self.rx_total} 0 0 0 0 0")

    def _on_wire(self, can_id, data, t):
        self.tx_ok += 1
        self.echoed += 1
        self.net.on_bus(can_id, data, t)
        self.batch.append([can_id, data.hex().upper()])
        self.rx_total += 1
        self.last_frame = t
        self.on_line(f"F {int(t * 1e6)} {can_id:03X} {len(data)} {data.hex().upper() or '-'}")

    # ---- stand-in analyzer ----
    def _begin_scan(self, t):
        """Measure first (as the firmware does), the scan only if that fails."""
        self.state, self.idx, self.any_reject, self.scan_start = "measure", 0, False, t
        self.step_start = t

    def _next(self, t):
        self.idx += 1
        self.step_start = t
        if self.idx < len(RATES):
            return
        self.on_line("X" if self.any_reject else "N")
        self.state, self.retry_at = "wait", t + RETRY_S

    def _analyzer(self, t, traffic_now):
        if self.state == "wait":
            if t >= self.retry_at:
                self._begin_scan(t)
            return
        if self.state == "measure":
            traffic = self.bitrate and t - self.last_traffic <= TRAFFIC_AGE
            # 256 falling edges, about one every 6 bits, at least a few ms
            if traffic and t - self.step_start >= max(0.003, EDGES * 6 / self.bitrate):
                r = self.bitrate
                ms = int((t - self.scan_start) * 1000)
                self.on_line(f"M {round(1e9 / r)} {r} {EDGES}")
                self.on_line(f"S {r} OK 1 3")
                self.on_line(f"L {r} {max(ms, 1)}")
                self.state, self.locked_rate, self.last_frame = "locked", r, t
            elif t - self.step_start >= MEASURE_WINDOW_S:
                self.on_line("M 0 0 0")
                self.state, self.step_start = "scan", t
            return
        if self.state == "locked":
            if traffic_now and self.bitrate != self.locked_rate:
                self.on_line("U errors 1")         # one error frame at the new rate
                self._begin_scan(t)
            elif t - self.last_frame >= SILENCE_S:
                self.on_line("U silence 0")
                self._begin_scan(t)
            return
        r = RATES[self.idx]
        ms = int((t - self.step_start) * 1000)
        traffic = self.bitrate and t - self.last_traffic <= TRAFFIC_AGE
        if traffic and r == self.bitrate:
            self.on_line(f"S {r} OK {max(ms, 1)} 3")
            self.on_line(f"L {r} {int((t - self.scan_start) * 1000)}")
            self.state, self.locked_rate, self.last_frame = "locked", r, t
        elif traffic and r >= self.bitrate / 2.5 and t - self.step_start >= REJECT_S:
            self.any_reject = True
            self.on_line(f"S {r} REJECT {ms} stuff")
            self._next(t)
        elif t - self.step_start >= QUIET_S:
            self.on_line(f"S {r} QUIET {ms} -")
            self._next(t)
