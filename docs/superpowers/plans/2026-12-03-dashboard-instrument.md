# Dashboard "instrument panel" Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A demo mode that simulates the whole bench on the PC, and the dashboard page rebuilt as the approved instrument panel.

**Architecture:** `demo.py` runs the existing ECU model and a stand-in analyzer that emits the real text protocol; `server.py --demo` feeds those lines and Pi messages into the unchanged `Hub`. The page (`static/`) is rewritten; it reads the same snapshot.

**Tech Stack:** Python 3.11 standard library (+ pyserial, already there), vanilla HTML/CSS/JS with inline SVG.

**Spec:** docs/superpowers/specs/2026-12-03-dashboard-instrument-design.md

## Global Constraints

- Only `tools/dashboard` changes; firmware, `tools/pi`, `compare.py`, `stm_protocol.py` unchanged.
- Colours: amber `#ffb547` = bus / user setting, green `#7ee0a1` = healthy, red `#ff6b6b` = fault or real loss.
- Fonts Chakra Petch + IBM Plex Mono via Google Fonts with system fallbacks (page works offline).
- Demo lines must be valid protocol lines (every one parses with `stm_protocol.parse`).
- Commits only after asking Yassine.

## Review Focus

- Demo bus off or network asleep while locked: `U silence 0` then `N`, never a stale lock — `test_bus_off_gives_n`.
- 83.3k in demo: `X`, never a lock — `test_unknown_rate_gives_x`.
- Babbling node: lower IDs win arbitration, others starve — `test_babble_starves_others`.
- Snapshot with no Pi state / no health yet (startup, hardware unplugged): page renders without errors — Node smoke test with an empty snapshot.
- Narrow window: single column, no horizontal scroll — checked by a 420 px screenshot.

---

### Task 1: Demo bench

**Files:** Create `tools/dashboard/demo.py`, `tools/dashboard/tests/test_demo.py`; modify `tools/dashboard/server.py` (`--demo`, `links.demo`).

**Interfaces:**
- Produces: `DemoBench(on_line: Callable[[str], None], on_pi: Callable[[dict], None])`, `.command(cmd: dict) -> bool` (same commands as the Pi: bitrate / input / fault), `.step(t: float) -> None` (advance the simulation to time `t` seconds, 5 ms ticks). Starts at 500 kbit/s, ignition off, emits `B 1.0 BENCH_ACK` first.
- Analyzer stand-in: scans `RATES` slowest first; for a candidate `r` ≠ bus rate: REJECT (20 ms) if `r >= bus / 2.5`, else QUIET (500 ms); bus rate: `S r OK 1 3` + `L r scan_ms` if frames were produced in the last 0.5 s, else QUIET; end of cycle with no lock: `X` if any REJECT else `N`, retry after 1 s. Locked: `F` line per frame on the bus; rate change → `U errors 1`; 2 s without frames → `U silence 0`. `H rx 0 0 0 0 0` every second.
- Bus: frames reach the ECUs (`Network.on_bus`) and the truth (`{"type":"tx"}` every 20 ms) only while the analyzer is locked (bench ACK: nobody else acknowledges). Per tick at most `bitrate / 130 * dt` frames, lowest ID first; the rest dropped (`tx_dropped`). `{"type":"state"}` every 200 ms like `ecusim`.

- [ ] Step 1: tests `test_boot_line_first`, `test_locks_at_500k` (ignition on, `L 500000 <2400..2600>` within 5 s, every line parses), `test_frames_match_truth` (Comparator: matched > 100, missed_locked 0, unexpected 0), `test_rate_change_relocks` (`U errors 1` then `L 250000`), `test_unknown_rate_gives_x`, `test_bus_off_gives_n`, `test_asleep_network_gives_n`, `test_babble_starves_others`.
- [ ] Step 2: run `python -m unittest discover -s tests` → fails (no module `demo`).
- [ ] Step 3: implement `demo.py`; `server.py --demo` runs a thread calling `step(time.monotonic())`, sets `hub.pi_send = demo.command`, `serial_ok = pi_ok = True`, `links.demo = True`.
- [ ] Step 4: tests pass; `server.py --demo` serves a snapshot that locks at 500k after ignition on.

### Task 2: Instrument-panel page

**Files:** Rewrite `tools/dashboard/static/index.html`, `style.css`, `app.js`.

**Interfaces:** Consumes the snapshot from `Hub.snapshot()` (+ `links.demo`) and posts the same commands to `/api/cmd`.

- [ ] Step 1: Node smoke test (scratchpad) rendering `app.js` against a fake DOM with (a) a live demo snapshot, (b) an empty startup snapshot (`pi: null`, `health: null`) → no exception.
- [ ] Step 2: write the page per the spec (three zones, dial with needle, keys, gauges, lamps, ECU modules, driver/fault controls, health, "what happened", folded details).
- [ ] Step 3: smoke test passes; screenshots at 1400 px (locked, mid-scan, fault) and 420 px read back and checked.
- [ ] Step 4: README/DASHBOARD.md screenshots and text updated; ask Yassine, then commit and push.
