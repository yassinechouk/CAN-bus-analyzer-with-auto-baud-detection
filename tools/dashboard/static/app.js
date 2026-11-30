"use strict";
// Dashboard page: renders the server snapshots (Server-Sent Events) and sends commands.

const RATES = [10000, 20000, 50000, 100000, 125000, 250000, 500000, 800000, 1000000];
const PI_RATES = [[50000, "50k"], [100000, "100k"], [125000, "125k"], [250000, "250k"], [500000, "500k"],
                  [1000000, "1M"], [83333, "83.3k (not in table)"], [0, "Bus off"]];
const LAMPS = [[1, "ENGINE"], [2, "ABS"], [4, "GEARBOX"], [8, "DOOR"], [16, "RPM"]];
const ECU_TITLES = {EMS: "Engine", ABS: "Brakes", TCU: "Gearbox", BCM: "Body", IPC: "Cluster"};
const STATE_TEXT = {waiting: "waiting", scanning: "scanning...", locked: "locked", no_traffic: "no traffic",
                    unknown_rate: "unknown rate"};

const $ = (id) => document.getElementById(id);
const esc = (s) => String(s ?? "").replace(/[&<>"]/g, (c) => ({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;"}[c]));
const rateText = (r) => r >= 1000000 ? `${r / 1e6}M` : r >= 1000 ? `${+(r / 1000).toFixed(1)}k` : `${r}`;
const speed = (r) => r >= 1000000 ? `${r / 1e6} Mbit/s` : `${+(r / 1000).toFixed(1)} kbit/s`;
const clock = (t) => new Date(t * 1000).toLocaleTimeString();

function send(cmd) {
  return fetch("/api/cmd", {method: "POST", headers: {"Content-Type": "application/json"}, body: JSON.stringify(cmd)});
}
const input = (key, value) => send({cmd: "input", key, value});
const fault = (kind, ecu, on) => send({cmd: "fault", kind, ecu, on});

// ---- static parts ----
for (const [rate, label] of PI_RATES) {
  const b = document.createElement("button");
  b.textContent = label;
  b.dataset.rate = rate;
  b.onclick = () => send({cmd: "bitrate", value: rate});
  $("rate-buttons").appendChild(b);
}
$("scan").innerHTML = RATES.map((r) => `<div class="cell" id="cell-${r}"><div class="r">${rateText(r)}</div><div class="s"></div></div>`).join("");

$("ignition").onchange = (e) => input("ignition", e.target.checked ? 1 : 0);
$("auto").onchange = (e) => input("auto", e.target.checked ? 1 : 0);
$("corrupt").onchange = (e) => fault("corrupt", "EMS", e.target.checked);
$("babble").onchange = (e) => fault("babble", null, e.target.checked);
$("reset-compare").onclick = () => send({cmd: "reset_compare"});
for (const [id, key] of [["throttle", "throttle"], ["brake", "brake"], ["load", "load_fps"]]) {
  $(id).oninput = (e) => { $(id + "-v").textContent = e.target.value; input(key, +e.target.value); };
}
document.querySelectorAll("[data-door]").forEach((box) => {
  box.onchange = () => {
    let mask = 0;
    document.querySelectorAll("[data-door]").forEach((b) => { if (b.checked) mask |= 1 << +b.dataset.door; });
    input("doors", mask);
  };
});

// ---- rendering ----
function setPill(id, on, text) {
  const p = $(id);
  p.classList.toggle("on", on);
  p.textContent = text;
}

function syncControl(id, value) {
  const el = $(id);
  if (document.activeElement === el) return;  // never fight the user
  if (el.type === "checkbox") el.checked = !!value;
  else { el.value = value; const out = $(id + "-v"); if (out) out.textContent = value; }
}

function renderScan(a) {
  for (const r of RATES) {
    const c = a.cells[r] || {};
    const el = $(`cell-${r}`);
    let cls = c.result || "";
    if (a.locked_rate === r) cls = "LOCKED";
    el.className = `cell ${cls} ${a.current === r ? "current" : ""}`;
    el.querySelector(".s").textContent = cls === "LOCKED" ? "LOCKED" : c.result ? `${c.result} ${c.ms} ms` : a.current === r ? "testing" : "";
  }
  $("events").innerHTML = a.events.slice().reverse().map(([t, text]) => `<li><span class="t">${clock(t)}</span>${esc(text)}</li>`).join("");
}

function tile(value, name, cls = "") {
  return `<div class="tile ${cls}"><div class="v">${esc(value)}</div><div class="n">${esc(name)}</div></div>`;
}

function renderCompare(s) {
  const t = s.compare.total;
  const decided = t.matched + t.missed_locked;
  const pct = decided ? (100 * t.matched / decided).toFixed(2) + " %" : "-";
  $("tiles").innerHTML = [
    tile(s.fps.truth, "frames/s on the bus"), tile(s.fps.seen, "frames/s seen"),
    tile(t.truth, "on the bus (total)"), tile(t.matched, "matched", "good"),
    tile(pct, "seen while locked", t.missed_locked ? "warn" : "good"),
    tile(t.missed_scan, "missed while scanning", t.missed_scan ? "warn" : ""),
    tile(t.missed_locked, "missed while locked", t.missed_locked ? "bad" : "good"),
    tile(t.unexpected, "unexpected", t.unexpected ? "bad" : "good"),
    tile(t.repeats, "repeats (retransmissions)"),
  ].join("");
  const h = s.analyzer.health;
  $("health").innerHTML = h ? [
    tile(h.rx_total, "frames received"), tile(h.fifo_ovr, "FIFO overruns", h.fifo_ovr ? "bad" : "good"),
    tile(h.ring_drop, "ring drops", h.ring_drop ? "bad" : "good"), tile(h.link_drop, "link drops", h.link_drop ? "bad" : "good"),
    tile(h.rec, "REC", h.rec ? "warn" : ""), tile(h.tec, "TEC", h.tec ? "warn" : ""),
    tile(s.links.bad_lines, "malformed lines", s.links.bad_lines ? "bad" : "good"),
  ].join("") : `<div class="hint">no health line yet</div>`;
  const losses = s.compare.losses;
  $("losses").innerHTML = losses.length ? losses.map((e) => `<li><span class="t">${e.age} s ago</span>${e.kind === "unexpected" ? "unexpected" : "missed"} ${e.id} ${esc(e.data)}</li>`).join("")
    : `<li class="hint">none</li>`;
  $("ids").innerHTML = s.compare.ids.map((r) => `<tr>
    <td class="mono">${r.id}</td><td>${esc(r.name)}</td><td>${r.truth}</td><td>${r.seen}</td><td>${r.matched}</td>
    <td>${r.missed_scan}</td><td class="${r.missed_locked ? "bad" : ""}">${r.missed_locked}</td>
    <td class="${r.unexpected ? "bad" : ""}">${r.unexpected}</td><td>${r.repeats}</td>
    <td class="mono">${esc(r.last_truth)}</td><td class="mono">${esc(r.last_seen)}</td></tr>`).join("");
}

function sig(name, value, unit = "") {
  return `<div class="sig">${name}: <b>${esc(value)}</b>${unit}</div>`;
}

function renderEcus(pi) {
  if (!pi) { $("ecus").innerHTML = `<div class="hint">waiting for the Pi...</div>`; return; }
  const e = pi.ecus;
  const body = {
    EMS: (v) => sig("rpm", v.rpm) + sig("throttle", v.throttle, " %") + sig("torque", v.torque, " %") + sig("coolant", v.coolant, " °C")
      + (v.torque_red ? sig("torque", "reduced") : "") + (v.limp ? sig("mode", "LIMP") : ""),
    ABS: (v) => sig("speed", (v.speed ?? 0).toFixed(1), " km/h") + sig("brake", v.brake, " %") + (v.abs_active ? sig("ABS", "ACTIVE") : ""),
    TCU: (v) => sig("gear", v.gear === 0 ? "N" : v.gear) + (v.limp ? sig("mode", "LIMP") : ""),
    BCM: (v) => sig("ignition", v.ignition ? "on" : "off") + sig("doors", (v.doors ?? 0).toString(2).padStart(4, "0")) + (v.chime ? sig("chime", "ON") : ""),
    IPC: (v) => sig("speed", v.speed, " km/h") + `<div class="lamps">${LAMPS.map(([bit, n]) => `<span class="lamp ${(v.warnings & bit) ? "on" : ""}">${n}</span>`).join("")}</div>`,
  };
  $("ecus").innerHTML = Object.keys(ECU_TITLES).map((name) => {
    const v = e[name] || {};
    const state = v.silent ? "killed" : v.awake ? "awake" : "asleep";
    return `<div class="ecu ${v.silent ? "silent" : v.awake ? "awake" : ""}">
      <div class="head">${ECU_TITLES[name]} <label class="kill"><input type="checkbox" data-kill="${name}" ${v.silent ? "checked" : ""}> kill</label></div>
      <div class="st">${name} · ${state}</div>${(body[name] || (() => ""))(v)}</div>`;
  }).join("");
  document.querySelectorAll("[data-kill]").forEach((b) => { b.onchange = () => fault("silent", b.dataset.kill, b.checked); });
  $("phase").textContent = pi.driver_phase === "manual" ? "" : `drive cycle: ${pi.driver_phase}`;
  const inp = pi.inputs;
  syncControl("ignition", inp.ignition);
  syncControl("auto", inp.auto);
  syncControl("throttle", inp.throttle);
  syncControl("brake", inp.brake);
  syncControl("load", inp.load_fps);
  syncControl("corrupt", e.EMS && e.EMS.corrupt);
  syncControl("babble", pi.babble);
  $("throttle").disabled = $("brake").disabled = !!inp.auto;
  document.querySelectorAll("[data-door]").forEach((b) => { if (document.activeElement !== b) b.checked = !!(inp.doors & (1 << +b.dataset.door)); });
}

function renderFrames(id, frames, isTruth) {
  $(id).innerHTML = frames.map((f) => `<tr><td>${isTruth ? clock(f.t) : (f.t / 1000).toFixed(1)}</td>
    <td>${f.id}</td><td>${esc(f.data)}</td><td>${esc(f.name)}</td><td title="${esc(f.text)}">${esc(f.text)}</td></tr>`).join("");
}

function render(s) {
  const a = s.analyzer;
  setPill("pill-serial", s.links.serial, s.links.serial ? "Analyzer connected" : "Analyzer not connected");
  setPill("pill-pi", s.links.pi, s.links.pi ? "Pi network connected" : "Pi not connected");
  $("pill-mode").textContent = a.mode ? `${a.mode} mode, fw ${a.version}` : "mode unknown (reset the analyzer to see it)";
  const piRate = s.pi ? s.pi.bitrate : null;
  $("pi-rate").textContent = piRate === null ? "-" : piRate ? speed(piRate) : "bus off";
  document.querySelectorAll("#rate-buttons button").forEach((b) => b.classList.toggle("active", +b.dataset.rate === piRate));
  $("an-status").textContent = a.state === "locked" ? `locked ${speed(a.locked_rate)} (scan ${a.lock_ms} ms)`
    : a.state === "scanning" && a.current ? `scanning ${rateText(a.current)}...` : STATE_TEXT[a.state] || a.state;
  renderScan(a);
  renderCompare(s);
  renderEcus(s.pi);
  $("pi-log").innerHTML = s.pi_log.slice().reverse().map(([t, m]) => `<li><span class="t">${clock(t)}</span>${esc(m)}</li>`).join("");
  renderFrames("truth", s.truth, true);
  renderFrames("seen", s.seen, false);
}

const source = new EventSource("/events");
source.onmessage = (ev) => render(JSON.parse(ev.data));
source.onerror = () => { setPill("pill-serial", false, "Dashboard server stopped"); setPill("pill-pi", false, "-"); };
