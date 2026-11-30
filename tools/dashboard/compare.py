"""Check the analyzer against the bus truth (frames the Pi really transmitted).

Frames are matched per identifier by their data; the alive counter in every simulated frame makes
them unique. Frames of one identifier keep their order on the bus, so when a match is found every
older unmatched frame of that identifier on the other side is unmatched for good.

  matched        truth frame also seen by the analyzer
  missed_scan    truth frame not seen, sent while the analyzer was not locked
  missed_locked  truth frame not seen while locked: a real loss (should match the H counters)
  unexpected     analyzer frame that never went on the bus (should stay 0)
  repeats        analyzer frame equal to the last matched one: the retransmission of an
                 unacknowledged frame, seen during the scan
"""
from collections import deque

COUNTERS = ("truth", "seen", "matched", "missed_scan", "missed_locked", "unexpected", "repeats")


class Comparator:
    def __init__(self, timeout_s=1.5):
        self.timeout = timeout_s
        self.reset()

    def reset(self):
        """Clear the counters. Frames still waiting for their pair are kept: the two copies of a
        frame arrive a few ms apart, and dropping one half would report a false loss."""
        for r in getattr(self, "rows", {}).values():
            r.update(dict.fromkeys(COUNTERS, 0))
        if not hasattr(self, "rows"):
            self.rows = {}
        self.losses = deque(maxlen=50)  # recent missed_locked / unexpected frames, for diagnosis

    def _row(self, can_id):
        r = self.rows.get(can_id)
        if r is None:
            r = dict.fromkeys(COUNTERS, 0)
            r.update(id=can_id, last_truth=None, last_seen=None, last_matched=None, T=deque(), S=deque())
            self.rows[can_id] = r
        return r

    @staticmethod
    def _find(q, data):
        for i, item in enumerate(q):
            if item[0] == data:
                return i
        return -1

    def _miss(self, r, entry):
        kind = "missed_scan" if not entry[2] else "missed_locked"
        r[kind] += 1
        if kind == "missed_locked":
            self.losses.append({"kind": kind, "id": r["id"], "data": entry[0], "t": entry[1]})

    def _orphan(self, r, entry):
        if entry[0] == r["last_matched"]:
            r["repeats"] += 1
        else:
            r["unexpected"] += 1
            self.losses.append({"kind": "unexpected", "id": r["id"], "data": entry[0], "t": entry[1]})

    def recent_losses(self):
        return list(self.losses)

    def truth(self, can_id, data, t, locked):
        r = self._row(can_id)
        r["truth"] += 1
        r["last_truth"] = data
        k = self._find(r["S"], data)
        if k < 0:
            r["T"].append((data, t, locked))
            return
        for _ in range(k):
            self._orphan(r, r["S"].popleft())
        r["S"].popleft()
        r["matched"] += 1
        r["last_matched"] = data
        while r["S"] and r["S"][0][0] == data:  # more copies of a retransmitted frame
            r["S"].popleft()
            r["repeats"] += 1

    def seen(self, can_id, data, t):
        r = self._row(can_id)
        r["seen"] += 1
        r["last_seen"] = data
        k = self._find(r["T"], data)
        if k >= 0:
            for _ in range(k):
                self._miss(r, r["T"].popleft())
            r["T"].popleft()
            r["matched"] += 1
            r["last_matched"] = data
        elif data == r["last_matched"]:
            r["repeats"] += 1
        else:
            r["S"].append((data, t))

    def expire(self, now):
        for r in self.rows.values():
            while r["T"] and now - r["T"][0][1] > self.timeout:
                self._miss(r, r["T"].popleft())
            while r["S"] and now - r["S"][0][1] > self.timeout:
                self._orphan(r, r["S"].popleft())

    def stats(self):
        ids, total = {}, dict.fromkeys(COUNTERS, 0)
        for can_id, r in self.rows.items():
            row = {k: r[k] for k in COUNTERS}
            row.update(last_truth=r["last_truth"], last_seen=r["last_seen"], pending=len(r["T"]) + len(r["S"]))
            ids[can_id] = row
            for k in COUNTERS:
                total[k] += r[k]
        return {"ids": ids, "total": total}
