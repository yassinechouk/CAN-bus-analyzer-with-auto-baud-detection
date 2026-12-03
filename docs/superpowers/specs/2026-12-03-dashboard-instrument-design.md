# Dashboard redesign "instrument panel": design

Date: 2026-12-03. Status: approved by Yassine ("OK BUILD IT") from the full-page mockup of direction A.

## Intent

The first dashboard worked but looked generated: a grid of identical cards, rows of stat tiles, pills, everything at the same weight. Yassine wants it clear, simple, easy to understand and beautiful. It is his own bench tool and the thing he shows to others.

## Approaches considered

- **A. Instrument panel** (chosen): one dark instrument face like a car cluster or a lab instrument; a tuning dial whose needle sweeps the 9 rates during a scan.
- B. One sentence: light editorial page, one live sentence, details folded. Rejected by Yassine.
- C. Bus timeline: frames flowing along a drawn wire, two lanes. Rejected by Yassine.

How it is built: only the page changes (`tools/dashboard/static`), plain HTML/CSS/JS with SVG gauges, served by the existing `server.py`. No framework: the page is small and the repo has no front-end build. Plus a demo mode (below).

## The page (as in the approved mockup)

Three zones, top to bottom, separated by hairlines (no boxed cards):

1. **The bus.** Large amber bus speed; status line (locked / scanning / no traffic / unknown rate, scan time, error frames of the last change); "frames caught N / N" with a bar and "missed · extra · frames/s". Tuning dial: 9 ticks on an even scale, label under each from the current scan (QUIET, ERROR, OK, LOCKED, testing); needle on the tested rate during a scan (animated between positions), on the locked rate when locked. Rate keys styled as physical keys: 50k 100k 125k 250k 500k 1M, 83.3k ?, OFF.
2. **The car.** Arc gauges rpm (0-7000) and speed (0-160 km/h), gear and coolant as digits, warning lamps ENGINE ABS GEARBOX DOOR RPM, five ECU modules (name, state awake/asleep/killed/limp, KILL/REVIVE). Driver and faults: ignition, auto drive (with phase), throttle and brake as vertical pedal bars (drag), doors on a car top view (click), "engine reports 9000 rpm", babbling node, extra load.
3. **The capture.** Analyzer health (FIFO overruns, ring drops, link drops, REC, TEC, malformed lines), "what happened" in plain sentences (analyzer events and Pi messages merged by time). Folded sections: frames side by side; per-message check table; recent losses.

Colour rule: amber = the bus and what the user sets; green = healthy / matched; red = a fault or a real loss. Fonts: Chakra Petch (numbers, labels), IBM Plex Mono (logs) from Google Fonts, with system fallbacks so the page still works offline.

Header telltales: ANALYZER, PI NETWORK (green when connected, dim when not), mode and firmware; **DEMO** in amber when the demo source is active.

## Demo mode

`server.py --demo`: no serial port, no Pi. The PC runs the real ECU model (`tools/pi/ecusim/model.py`) with an ideal bus (every frame echoed) and a simulated analyzer that follows the documented behaviour: on a rate change it reports `U errors 1`, steps through the candidates slowest first (QUIET below the bus rate, REJECT for rates within a factor of 2 around it... as the real bench shows: QUIET far below, REJECT near, OK + L at the bus rate), locks, then reports every frame, `N` when the bus is off or the network sleeps, `X` at 83.3k, an `H` line every second. Its lines go through the same parser and comparison as real ones, so the page cannot tell the difference except for the DEMO telltale. *(builder's call: timings use the measured lock times, 0.5 s per QUIET step)*

## Non-goals

No new measurements, no change to the firmware, simulator protocol or comparison logic. Phone layout must not break (single column), but the target is a laptop screen.

## Left to the builder

Exact gauge geometry, animation timing, spacing.
