"""Parser for the analyzer's text lines (README "Output protocol") and a tracker of its state."""
import re

RATES = (10000, 20000, 50000, 100000, 125000, 250000, 500000, 800000, 1000000)

_HEX = re.compile(r"^[0-9A-F]*$")
_INT = re.compile(r"^[0-9]+$")


def _int(s):
    if not _INT.match(s):
        raise ValueError(s)
    return int(s)


def parse(line):
    """Return one event dict for a valid line, or None (malformed lines are never guessed)."""
    p = line.strip().split(" ")
    try:
        k = p[0]
        if k == "F" and len(p) == 5:
            ident, dlc, data = p[2], _int(p[3]), p[4]
            if len(ident) not in (3, 8) or not _HEX.match(ident) or dlc > 8:
                return None
            rtr = data == "R"
            if rtr or data == "-":
                if data == "-" and dlc != 0:
                    return None
                data = ""
            elif not _HEX.match(data) or len(data) != 2 * dlc:
                return None
            return {"k": "F", "t_us": _int(p[1]), "id": int(ident, 16), "ext": len(ident) == 8,
                    "dlc": dlc, "rtr": rtr, "data": data}
        if k == "S" and len(p) == 5 and p[2] in ("REJECT", "QUIET", "OK"):
            return {"k": "S", "rate": _int(p[1]), "result": p[2], "ms": _int(p[3]), "detail": p[4]}
        if k == "M" and len(p) == 4:
            return {"k": "M", "bit_ns": _int(p[1]), "rate": _int(p[2]), "edges": _int(p[3])}
        if k == "L" and len(p) == 3:
            return {"k": "L", "rate": _int(p[1]), "scan_ms": _int(p[2])}
        if k == "U" and len(p) == 3:
            return {"k": "U", "reason": p[1], "errors": _int(p[2])}
        if k in ("N", "X") and len(p) == 1:
            return {"k": k}
        if k == "H" and len(p) == 7:
            names = ("rx_total", "fifo_ovr", "ring_drop", "link_drop", "rec", "tec")
            return dict({"k": "H"}, **{n: _int(v) for n, v in zip(names, p[1:])})
        if k == "B" and len(p) == 3:
            return {"k": "B", "version": p[1], "mode": p[2]}
    except ValueError:
        return None
    return None


class LineSplitter:
    """Turns bytes read in bulk from the serial port into text lines.

    Why: reading one byte per call (pyserial readline) cannot keep up with a flooded bus
    (about 100 kB/s); the driver buffer then overflows and whole USB packets are lost
    (MEASUREMENTS.md C13). The reader takes everything waiting at once and splits it here.
    """

    MAX_LINE = 256  # far longer than any analyzer line: without an end of line it is noise

    def __init__(self):
        self.buf = b""

    def feed(self, data):
        self.buf += data
        *lines, self.buf = self.buf.split(b"\n")
        if len(self.buf) > self.MAX_LINE:
            self.buf = b""
        return [line.rstrip(b"\r").decode("ascii", "replace") for line in lines]


def _rate_text(rate):
    return f"{round(rate / 1000, 1):g} kbit/s" if rate < 1000000 else f"{rate / 1000000:g} Mbit/s"


class AnalyzerState:
    """What the analyzer is doing, rebuilt from its lines."""

    def __init__(self):
        self.mode = None
        self.version = None
        self.state = "waiting"
        self.locked_rate = None
        self.lock_ms = None
        self.current = None
        self.health = None
        self.measure = None  # last bit-time measurement: rate (0 = failed), bit_ns, edges
        self.frames = 0
        self.events = []
        self._clear_cells()

    def _clear_cells(self):
        self.cells = {r: {"result": None, "ms": None, "detail": None} for r in RATES}

    def _event(self, t, text):
        self.events.append([t, text])
        del self.events[:-100]

    def apply(self, ev, t):
        if ev is None:
            return
        k = ev["k"]
        if k == "F":
            self.frames += 1
        elif k == "H":
            self.health = {n: v for n, v in ev.items() if n != "k"}
        elif k == "B":
            self.mode, self.version = ev["mode"], ev["version"]
            self._clear_cells()
            self.state, self.current, self.locked_rate = "measuring", None, None
            self._event(t, f"Analyzer started (firmware {ev['version']}, {ev['mode'].replace('_', ' ')} mode)")
        elif k == "S":
            if ev["rate"] == RATES[0]:
                self._clear_cells()  # a new scan cycle
            if ev["rate"] in self.cells:
                self.cells[ev["rate"]] = {"result": ev["result"], "ms": ev["ms"], "detail": ev["detail"]}
            if self.state != "locked":
                self.state = "scanning"
            i = RATES.index(ev["rate"]) if ev["rate"] in RATES else len(RATES)
            self.current = RATES[i + 1] if i + 1 < len(RATES) else None
        elif k == "M":
            self.measure = {"rate": ev["rate"], "bit_ns": ev["bit_ns"], "edges": ev["edges"]}
            if ev["rate"]:
                self._event(t, f"Analyzer measured {_rate_text(ev['rate'])} (one bit = {ev['bit_ns'] / 1000:g} us, "
                               f"{ev['edges']} edges), confirming")
            else:
                self._event(t, f"Analyzer could not measure the bit time ({ev['edges']} edges), scanning instead")
        elif k == "L":
            self.state, self.locked_rate, self.lock_ms, self.current = "locked", ev["rate"], ev["scan_ms"], None
            self._event(t, f"Analyzer locked at {_rate_text(ev['rate'])} in {ev['scan_ms'] / 1000:.1f} s")
        elif k == "U":
            if ev["reason"] == "silence":
                text = "Analyzer lost the lock: the bus went silent"
            else:
                n = ev["errors"]
                text = f"Analyzer lost the lock: {n} error frame{'s' if n != 1 else ''} at a new speed"
            self._event(t, text)
            self._clear_cells()
            self.state, self.locked_rate, self.current = "measuring", None, None
            self.measure = None  # it measured the old speed
        elif k == "N":
            self.state, self.current = "no_traffic", None
            self._event(t, "Analyzer: no traffic on the bus")
        elif k == "X":
            self.state, self.current = "unknown_rate", None
            self._event(t, "Analyzer: traffic at an unknown speed")

    def locked(self):
        return self.state == "locked"

    def snapshot(self):
        return {"state": self.state, "mode": self.mode, "version": self.version, "current": self.current,
                "locked_rate": self.locked_rate, "lock_ms": self.lock_ms, "health": self.health,
                "frames": self.frames, "events": self.events[-40:], "measure": self.measure,
                "cells": {str(r): c for r, c in self.cells.items()}}
