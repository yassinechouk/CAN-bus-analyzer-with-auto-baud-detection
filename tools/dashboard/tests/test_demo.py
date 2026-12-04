"""Tests for the demo bench (no hardware): the stand-in analyzer must speak the real protocol.

Run from tools/dashboard:  python -m unittest discover -s tests -v
"""
import unittest

from compare import Comparator
from demo import DemoBench
from stm_protocol import parse


class Rig:
    def __init__(self):
        self.lines, self.pi = [], []
        self.comp = Comparator()
        self.locked = False
        self.bench = DemoBench(self.on_line, self.on_pi)
        self.t = 0.0

    def on_line(self, line):
        self.lines.append((self.t, line))
        ev = parse(line)
        if ev and ev["k"] == "L":
            self.locked = True
        elif ev and ev["k"] in ("U", "N", "X"):
            self.locked = False
        elif ev and ev["k"] == "F":
            self.comp.seen(ev["id"], ev["data"], self.t)

    def on_pi(self, obj):
        self.pi.append(obj)
        if obj["type"] == "tx":
            for can_id, data in obj["f"]:
                self.comp.truth(can_id, data, self.t, self.locked)

    def run(self, seconds):
        end = self.t + seconds
        while self.t < end:
            self.t = round(self.t + 0.01, 3)
            self.bench.step(self.t)

    def cmd(self, **kw):
        self.assertok = self.bench.command(kw)
        return self.assertok

    def kinds(self, since=0.0):
        return [line for t, line in self.lines if t >= since]


class DemoTest(unittest.TestCase):
    def test_boot_line_first(self):
        r = Rig()
        r.run(0.1)
        self.assertEqual(r.lines[0][1], "B 1.0 BENCH_ACK")

    def test_locks_at_500k(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.run(5.0)
        for _, line in r.lines:
            self.assertIsNotNone(parse(line), line)
        locks = [parse(line) for _, line in r.lines if line.startswith("L ")]
        self.assertTrue(locks, "no lock")
        self.assertEqual(locks[0]["rate"], 500000)
        self.assertLess(locks[0]["scan_ms"], 100, "the analyzer measures the bit time: a few ms, not a scan")
        self.assertIn("M 2000 500000 256", [line for _, line in r.lines])

    def test_frames_match_truth(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.run(8.0)
        r.comp.expire(r.t + 5)
        t = r.comp.stats()["total"]
        self.assertGreater(t["matched"], 100)
        self.assertEqual((t["missed_locked"], t["unexpected"]), (0, 0))

    def test_rate_change_relocks(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.run(5.0)
        t0 = r.t
        self.assertTrue(r.cmd(cmd="bitrate", value=250000))
        r.run(4.0)
        after = r.kinds(t0)
        self.assertIn("U errors 1", after)
        self.assertTrue(any(line.startswith("L 250000 ") for line in after), after[:12])
        self.assertTrue(any(o["type"] == "log" for o in r.pi))

    def test_83k_is_measured_and_locked(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.cmd(cmd="bitrate", value=83333)
        r.run(3.0)
        lines = [line for _, line in r.lines]
        self.assertTrue(any(line.startswith("M 12000 83333 ") for line in lines), lines[:6])
        self.assertTrue(any(line.startswith("L 83333 ") for line in lines))
        self.assertNotIn("X", lines)

    def test_no_traffic_measure_fails_then_scan(self):
        r = Rig()
        r.run(6.0)
        lines = [line for _, line in r.lines]
        self.assertIn("M 0 0 0", lines)
        self.assertIn("S 10000 QUIET 500 -", lines)

    def test_bus_off_gives_n(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.run(5.0)
        t0 = r.t
        r.cmd(cmd="bitrate", value=0)
        r.run(10.0)
        after = r.kinds(t0)
        self.assertIn("U silence 0", after)
        self.assertIn("N", after)
        self.assertFalse(any(line.startswith("L ") for line in after))

    def test_asleep_network_gives_n(self):
        r = Rig()
        r.run(6.0)  # ignition never switched on: the network sleeps
        self.assertIn("N", [line for _, line in r.lines])

    def test_bitrate_out_of_range_refused(self):
        r = Rig()
        r.cmd(cmd="bitrate", value=2000000)
        r.run(0.5)
        logs = [o["msg"] for o in r.pi if o["type"] == "log"]
        self.assertTrue(any("outside the allowed range" in m for m in logs), logs)
        state = [o for o in r.pi if o["type"] == "state"][-1]
        self.assertEqual((state["bitrate"], state["bitrate_actual"]), (500000, 500000))

    def test_any_rate_in_range(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.cmd(cmd="bitrate", value=47619)
        r.run(3.0)
        self.assertTrue(any(line.startswith("L 47619 ") for _, line in r.lines))
        state = [o for o in r.pi if o["type"] == "state"][-1]
        self.assertEqual(state["bitrate_actual"], 47619)

    def test_babble_starves_others(self):
        r = Rig()
        r.cmd(cmd="input", key="ignition", value=1)
        r.run(5.0)
        r.cmd(cmd="fault", kind="babble", on=True)
        n0 = len(r.pi)
        r.run(2.0)
        ids = [i for o in r.pi[n0:] if o["type"] == "tx" for i, _ in o["f"]]
        self.assertGreater(ids.count(0x050), 1000)
        self.assertLess(ids.count(0x0C0), 20, "the engine frames should be starved")
        state = [o for o in r.pi if o["type"] == "state"][-1]
        self.assertGreater(state["tx_dropped"], 0)


if __name__ == "__main__":
    unittest.main()
