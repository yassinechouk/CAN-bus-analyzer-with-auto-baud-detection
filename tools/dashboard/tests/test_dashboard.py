"""Unit tests for the dashboard logic (no serial port, no network).

Run from tools/dashboard:  python -m unittest discover -s tests -v
"""
import unittest

from stm_protocol import parse, AnalyzerState, LineSplitter
from compare import Comparator


class ParseTest(unittest.TestCase):
    def test_frame_standard(self):
        self.assertEqual(parse("F 1234567 0C0 8 1F40003C00000007"),
                         {"k": "F", "t_us": 1234567, "id": 0x0C0, "ext": False, "dlc": 8, "rtr": False,
                          "data": "1F40003C00000007"})

    def test_frame_extended_remote_empty(self):
        self.assertEqual(parse("F 5 18DAF110 1 R")["ext"], True)
        self.assertEqual(parse("F 5 18DAF110 1 R")["rtr"], True)
        self.assertEqual(parse("F 5 123 0 -")["data"], "")

    def test_other_lines(self):
        self.assertEqual(parse("B 1.0 BENCH_ACK"), {"k": "B", "version": "1.0", "mode": "BENCH_ACK"})
        self.assertEqual(parse("S 250000 REJECT 0 stuff"),
                         {"k": "S", "rate": 250000, "result": "REJECT", "ms": 0, "detail": "stuff"})
        self.assertEqual(parse("L 500000 2501"), {"k": "L", "rate": 500000, "scan_ms": 2501})
        self.assertEqual(parse("U errors 1"), {"k": "U", "reason": "errors", "errors": 1})
        self.assertEqual(parse("N"), {"k": "N"})
        self.assertEqual(parse("X"), {"k": "X"})
        self.assertEqual(parse("H 60155 0 15815 32008 0 0"),
                         {"k": "H", "rx_total": 60155, "fifo_ovr": 0, "ring_drop": 15815, "link_drop": 32008,
                          "rec": 0, "tec": 0})

    def test_measure_line(self):
        self.assertEqual(parse("M 2000 500000 256"), {"k": "M", "bit_ns": 2000, "rate": 500000, "edges": 256})
        self.assertEqual(parse("M 0 0 5")["rate"], 0)
        self.assertIsNone(parse("M 2000 500000"))

    def test_garbage(self):
        for bad in ("", "F 12 0C0", "F x 0C0 8 00", "S 1 MAYBE 0 -", "H 1 2 3", "Q", "F 1 0C0 9 00", "F 1 0C0 2 0"):
            self.assertIsNone(parse(bad), bad)


class AnalyzerStateTest(unittest.TestCase):
    def feed(self, a, *lines, t=0.0):
        for line in lines:
            a.apply(parse(line), t)

    def test_scan_then_lock(self):
        a = AnalyzerState()
        self.feed(a, "B 1.0 BENCH_ACK", "S 10000 QUIET 500 -", "S 20000 REJECT 290 stuff")
        s = a.snapshot()
        self.assertEqual(s["state"], "scanning")
        self.assertEqual(s["current"], 50000)
        self.assertEqual(s["cells"]["20000"]["result"], "REJECT")
        self.feed(a, "S 500000 OK 1 3", "L 500000 2291")
        s = a.snapshot()
        self.assertEqual((s["state"], s["locked_rate"], s["current"]), ("locked", 500000, None))
        self.assertEqual(s["mode"], "BENCH_ACK")

    def test_lost_starts_new_scan(self):
        a = AnalyzerState()
        self.feed(a, "S 10000 QUIET 500 -", "S 500000 OK 1 3", "L 500000 10", "U errors 1")
        s = a.snapshot()
        # the analyzer measures the bit time first: no candidate rate yet
        self.assertEqual((s["state"], s["current"], s["locked_rate"]), ("measuring", None, None))
        self.assertEqual(s["cells"]["10000"]["result"], None, "cells must be cleared for the new scan")

    def test_new_cycle_clears_cells(self):
        a = AnalyzerState()
        self.feed(a, "S 10000 QUIET 500 -", "S 1000000 QUIET 500 -", "N")
        self.assertEqual(a.snapshot()["state"], "no_traffic")
        self.feed(a, "S 10000 QUIET 500 -")
        s = a.snapshot()
        self.assertEqual(s["cells"]["1000000"]["result"], None)
        self.assertEqual(s["state"], "scanning")

    def test_unknown_and_events(self):
        a = AnalyzerState()
        self.feed(a, "X")
        s = a.snapshot()
        self.assertEqual(s["state"], "unknown_rate")
        self.assertTrue(any("unknown" in e[1].lower() for e in s["events"]))

    def test_measure_then_lock(self):
        a = AnalyzerState()
        self.feed(a, "M 12000 83333 140", "S 83333 OK 1 3", "L 83333 160")
        s = a.snapshot()
        self.assertEqual((s["state"], s["locked_rate"]), ("locked", 83333))
        self.assertEqual(s["measure"], {"rate": 83333, "bit_ns": 12000, "edges": 140})
        self.assertTrue(any("measured" in e[1].lower() and "83.3 kbit/s" in e[1] for e in s["events"]))

    def test_lost_lock_forgets_old_measure(self):
        a = AnalyzerState()
        self.feed(a, "M 2000 500000 256", "S 500000 OK 1 3", "L 500000 5", "U errors 1")
        self.assertIsNone(a.snapshot()["measure"], "a measurement of the old speed must not show as current")

    def test_failed_measure_event(self):
        a = AnalyzerState()
        self.feed(a, "M 0 0 3")
        self.assertEqual(a.snapshot()["measure"]["rate"], 0)
        self.assertTrue(any("could not measure" in e[1].lower() for e in a.snapshot()["events"]))

    def test_health(self):
        a = AnalyzerState()
        self.feed(a, "H 10 0 1 2 3 4")
        self.assertEqual(a.snapshot()["health"]["link_drop"], 2)


class CompareTest(unittest.TestCase):
    def test_match_any_order(self):
        c = Comparator(timeout_s=1.5)
        c.truth(0x0C0, "AA01", 0.0, locked=True)
        c.seen(0x0C0, "AA01", 0.1)
        c.seen(0x1A0, "BB01", 0.1)         # analyzer first, truth later
        c.truth(0x1A0, "BB01", 0.2, locked=True)
        c.expire(5.0)
        s = c.stats()
        self.assertEqual(s["total"]["matched"], 2)
        self.assertEqual(s["total"]["missed_locked"] + s["total"]["unexpected"], 0)

    def test_missed_split_by_lock_state(self):
        c = Comparator(timeout_s=1.5)
        c.truth(0x0C0, "01", 0.0, locked=False)
        c.truth(0x0C0, "02", 0.0, locked=True)
        c.expire(1.0)
        self.assertEqual(c.stats()["total"]["missed_locked"], 0, "too early to call it missed")
        c.expire(2.0)
        t = c.stats()["total"]
        self.assertEqual((t["missed_scan"], t["missed_locked"]), (1, 1))

    def test_skipped_frame_missed_at_once(self):
        c = Comparator(timeout_s=1.5)
        for d in ("01", "02", "03"):
            c.truth(0x0C0, d, 0.0, locked=True)
        c.seen(0x0C0, "01", 0.0)
        c.seen(0x0C0, "03", 0.0)            # 02 was skipped: frames of one id stay in order
        t = c.stats()["total"]
        self.assertEqual((t["matched"], t["missed_locked"]), (2, 1))

    def test_unexpected(self):
        c = Comparator(timeout_s=1.5)
        c.seen(0x123, "FF", 0.0)
        c.expire(2.0)
        self.assertEqual(c.stats()["total"]["unexpected"], 1)

    def test_retransmissions_are_repeats(self):
        c = Comparator(timeout_s=1.5)
        for _ in range(4):                  # unacknowledged frame seen 4 times during the scan
            c.seen(0x0C0, "AA", 0.0)
        c.truth(0x0C0, "AA", 0.5, locked=True)  # echoed once, when finally acknowledged
        c.seen(0x0C0, "AA", 0.6)
        c.expire(5.0)
        t = c.stats()["total"]
        self.assertEqual((t["matched"], t["repeats"], t["unexpected"]), (1, 4, 0))

    def test_per_id_stats(self):
        c = Comparator(timeout_s=1.5)
        c.truth(0x0C0, "01", 0.0, locked=True)
        c.seen(0x0C0, "01", 0.0)
        row = c.stats()["ids"][0x0C0]
        self.assertEqual((row["truth"], row["seen"], row["matched"]), (1, 1, 1))
        self.assertEqual((row["last_truth"], row["last_seen"]), ("01", "01"))

    def test_recent_losses_listed(self):
        c = Comparator(timeout_s=1.5)
        c.truth(0x0C0, "01", 0.0, locked=True)
        c.seen(0x123, "FF", 0.0)
        c.expire(2.0)
        kinds = sorted((e["kind"], e["id"], e["data"]) for e in c.recent_losses())
        self.assertEqual(kinds, [("missed_locked", 0x0C0, "01"), ("unexpected", 0x123, "FF")])

    def test_reset_keeps_frames_in_flight(self):
        c = Comparator(timeout_s=1.5)
        c.seen(0x0C0, "01", 0.0)           # analyzer copy arrives first...
        c.reset()                           # ...the user resets the counters...
        c.truth(0x0C0, "01", 0.01, locked=True)  # ...then the Pi copy of the same frame
        c.expire(5.0)
        t = c.stats()["total"]
        self.assertEqual((t["missed_locked"], t["unexpected"]), (0, 0), "a reset must not create losses")

    def test_reset(self):
        c = Comparator()
        c.truth(0x0C0, "01", 0.0, locked=True)
        c.reset()
        self.assertEqual(c.stats()["total"]["truth"], 0)


class LineSplitterTest(unittest.TestCase):
    """The serial reader takes bytes in bulk chunks (one byte per call lost data at 100 kB/s)."""

    def test_lines_cut_across_chunks(self):
        s = LineSplitter()
        self.assertEqual(s.feed(b"F 1 0C0 1 0"), [])
        self.assertEqual(s.feed(b"1\r\nN\r\nL 5000"), ["F 1 0C0 1 01", "N"])
        self.assertEqual(s.feed(b"00 3\r\n"), ["L 500000 3"])

    def test_cr_lf_cut_between_chunks(self):
        s = LineSplitter()
        self.assertEqual(s.feed(b"X\r"), [])
        self.assertEqual(s.feed(b"\nN\r\n"), ["X", "N"])

    def test_garbage_bytes_never_raise(self):
        self.assertEqual(LineSplitter().feed(b"\xff\xfeH\r\n"), ["��H"])

    def test_runaway_line_is_dropped(self):
        s = LineSplitter()
        s.feed(b"A" * 5000)              # no end of line: noise, not a line
        self.assertEqual(s.feed(b"\r\nN\r\n"), ["", "N"])


if __name__ == "__main__":
    unittest.main()
