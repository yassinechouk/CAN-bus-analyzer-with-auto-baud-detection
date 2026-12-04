"use strict";
// CAN bench instrument panel. Builds the controls once, then updates text and classes from the
// server snapshots (Server-Sent Events, 5 per second). Commands go to /api/cmd.

const RATES = [10000, 20000, 50000, 100000, 125000, 250000, 500000, 800000, 1000000];
const KEYS = [[50000, "50k"], [100000, "100k"], [125000, "125k"], [250000, "250k"], [500000, "500k"],
              [1000000, "1M"], [83333, "83.3k", "alt gap"], [33333, "33.3k", "alt"], [0, "OFF", "alt"]];
const LAMPS = [[1, "ENGINE"], [2, "ABS"], [4, "GEARBOX"], [8, "DOOR"], [16, "RPM"]];
const ECUS = [["EMS", "Engine"], ["ABS", "Brakes"], ["TCU", "Gearbox"], ["BCM", "Body"], ["IPC", "Cluster"]];
const WORD = {QUIET: "QUIET", REJECT: "ERROR", OK: "OK"};

const $ = (id) => document.getElementById(id);
const esc = (s) => String(s ?? "").replace(/[&<>"]/g, (c) => ({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;"}[c]));
const short = (r) => (r >= 1e6 ? `${r / 1e6}M` : `${+(r / 1000).toFixed(1)}k`);
const clock = (t) => new Date(t * 1000).toLocaleTimeString([], {hour12: false});
const num = (n) => Number(n || 0).toLocaleString("fr-FR");  // 23 188: thin spaces read like an instrument

let snap = null;      // last snapshot, for the controls
let piReady = false;

function send(cmd) {
  return fetch("/api/cmd", {method: "POST", headers: {"Content-Type": "application/json"}, body: JSON.stringify(cmd)});
}
const input = (key, value) => send({cmd: "input", key, value});
const fault = (kind, ecu, on) => send({cmd: "fault", kind, ecu, on});

// ---------------------------------------------------------------- build once
function arc(id, unit) {
  $(id).innerHTML = `<svg viewBox="0 0 136 80"><path class="arc-bg" d="M10 72 A58 58 0 0 1 126 72"/>
    <path class="arc" pathLength="100" stroke-dasharray="100" stroke-dashoffset="100" d="M10 72 A58 58 0 0 1 126 72"/></svg>
    <div class="v">—</div><div class="u">${unit}</div>`;
}
arc("g-rpm", "RPM");
arc("g-speed", "KM/H");

$("dial").insertAdjacentHTML("afterbegin", RATES.map((r, i) =>
  `<div class="tick" id="tick-${r}" style="left:${(100 * i) / (RATES.length - 1)}%"><b>${short(r)}</b><em></em></div>`).join(""));

for (const [rate, label, cls] of KEYS) {
  const b = document.createElement("button");
  b.className = `key ${cls || ""}`;
  b.textContent = label;
  b.dataset.rate = rate;
  b.title = rate === 83333 || rate === 33333 ? "Not in the analyzer's table of 9 speeds: it is found by measuring the bit time" : rate ? `${short(rate)}bit/s` : "Switch the bus off";
  b.onclick = () => {
    send({cmd: "bitrate", value: rate});
    $("set-input").value = rate ? rate : "off";
    $("set-msg").textContent = "";
  };
  $("keys").appendChild(b);
}

$("lamps").innerHTML = LAMPS.map(([bit, n]) => `<span class="lamp" data-bit="${bit}">${n}</span>`).join("");
$("ecus").innerHTML = ECUS.map(([k, n]) => `<div class="ecu" id="ecu-${k}"><div class="top"><span class="n">${n}</span>
  <button class="kill" data-ecu="${k}">KILL</button></div><div class="st">—</div></div>`).join("");
document.querySelectorAll(".kill").forEach((b) => {
  b.onclick = () => { const e = snap?.pi?.ecus?.[b.dataset.ecu]; fault("silent", b.dataset.ecu, !(e && e.silent)); };
});

$("sw-ignition").onclick = () => input("ignition", snap?.pi?.inputs?.ignition ? 0 : 1);
$("sw-auto").onclick = () => input("auto", snap?.pi?.inputs?.auto ? 0 : 1);
$("sw-corrupt").onclick = () => fault("corrupt", "EMS", !snap?.pi?.ecus?.EMS?.corrupt);
$("sw-babble").onclick = () => fault("babble", null, !snap?.pi?.babble);
$("load").oninput = (e) => { $("load-v").textContent = `${e.target.value}/s`; throttled("load_fps", +e.target.value); };
document.querySelectorAll(".door").forEach((d) => {
  d.onclick = () => input("doors", (snap?.pi?.inputs?.doors || 0) ^ (1 << +d.dataset.door));
});
$("reset").onclick = () => send({cmd: "reset_compare"});

// Free speed entry: "83333", "83.3k", "1M", "off". Checked here, and again on the Pi.
const RATE_MIN = 5000;
const RATE_MAX = 1000000;
function parseRate(text) {
  const t = text.trim().toLowerCase().replace(/[\s_]/g, "").replace(",", ".");
  if (t === "off" || t === "0") return 0;
  const m = t.match(/^(\d+(?:\.\d+)?)(k|m)?(bit\/s|bps)?$/);
  if (!m) return null;
  return Math.round(parseFloat(m[1]) * (m[2] === "k" ? 1e3 : m[2] === "m" ? 1e6 : 1));
}
$("set-form").onsubmit = (ev) => {
  ev.preventDefault();
  const v = parseRate($("set-input").value);
  const msg = $("set-msg");
  const bad = v === null || (v !== 0 && (v < RATE_MIN || v > RATE_MAX));
  $("set-input").classList.toggle("bad", bad);
  msg.classList.toggle("bad", bad);
  if (bad) {
    msg.textContent = v === null ? "Type a number, e.g. 250000, 83.3k or 1M" : `${num(v)} bit/s is out of range: 5 000 to 1 000 000 bit/s`;
    return;
  }
  send({cmd: "bitrate", value: v});
  msg.textContent = v ? `Sent ${num(v)} bit/s to the Pi` : "Bus switched off";
};
$("set-input").oninput = () => { $("set-input").classList.remove("bad"); $("set-msg").classList.remove("bad"); $("set-msg").textContent = ""; };

// Continuous controls send at most every 80 ms.
const lastSent = {};
function throttled(key, value) {
  const now = performance.now();
  if (now - (lastSent[key] || 0) > 80) { lastSent[key] = now; input(key, value); }
  clearTimeout(throttled[key]);
  throttled[key] = setTimeout(() => input(key, value), 120);
}

// Pedals: drag up and down on the bar.
let dragging = null;
for (const p of document.querySelectorAll(".pedal")) {
  const bar = p.querySelector(".t");
  const set = (ev) => {
    const r = bar.getBoundingClientRect();
    const v = Math.round(Math.max(0, Math.min(100, (100 * (r.bottom - ev.clientY)) / r.height)));
    p.querySelector("i").style.height = `${v}%`;
    p.querySelector("b").textContent = `${v}%`;
    throttled(p.dataset.input, v);
  };
  bar.addEventListener("pointerdown", (ev) => {
    if (!piReady || snap?.pi?.inputs?.auto) return;
    dragging = p; bar.setPointerCapture(ev.pointerId); set(ev);
  });
  bar.addEventListener("pointermove", (ev) => { if (dragging === p) set(ev); });
  bar.addEventListener("pointerup", () => { dragging = null; });
}

// ---------------------------------------------------------------- update
function rateParts(r) {
  if (r === null || r === undefined) return ["—", ""];
  if (r === 0) return ["OFF", ""];
  return r >= 1e6 ? [`${r / 1e6}`, "Mbit/s"] : [`${+(r / 1000).toFixed(1)}`, "kbit/s"];
}

function renderHeader(s) {
  $("t-demo").hidden = !s.links.demo;
  $("t-analyzer").classList.toggle("on", s.links.serial);
  $("t-pi").classList.toggle("on", s.links.pi);
  const a = s.analyzer;
  $("t-mode").textContent = !s.links.serial ? "" : a.mode ? `${a.mode.replace("_", " ")} · FW ${a.version}` : "MODE ? · reset the analyzer to see it";
}

const took = (ms) => (ms < 1000 ? `${ms} ms` : `${(ms / 1000).toFixed(1)} s`);

// Frames lost inside the analyzer per second (FIFO + ring + link), from its health counters,
// over the last 2 s. Why: "capturing every frame" must never be shown while it is losing some
// (a lone node nobody acknowledges floods a 1 Mbit/s bus, MEASUREMENTS.md C13).
let lossMark = null;
function lossRate(h) {
  if (!h) return 0;
  const total = h.fifo_ovr + h.ring_drop + h.link_drop;
  const now = Date.now();
  if (!lossMark || total < lossMark.total) lossMark = { total, t: now, rate: 0 };  // reboot: counters at 0
  else if (now - lossMark.t >= 2000) {
    lossMark = { total, t: now, rate: ((total - lossMark.total) * 1000) / (now - lossMark.t) };
  }
  return lossMark.rate;
}

function renderBus(s) {
  const a = s.analyzer;
  const bus = s.pi ? s.pi.bitrate : null;                                  // what was asked
  const real = s.pi ? (s.pi.bitrate_actual ?? s.pi.bitrate) : null;       // what the chip makes
  const locked = a.state === "locked";

  // ---- zone 1: the speed measured by the analyzer
  const ms = a.measure;
  let mval = null;
  let detail = "—";
  if (ms && ms.rate) {
    mval = ms.rate;
    detail = `one bit = <b>${(ms.bit_ns / 1000).toFixed(3)} µs</b> · ${ms.edges} edges timed`
      + (locked ? ` · locked in <b>${took(a.lock_ms)}</b>` : " · confirming…");
  } else if (locked) {
    mval = a.locked_rate;
    detail = `found by scanning its 9 speeds in <b>${took(a.lock_ms)}</b> (nothing to measure)`;
  } else if (ms) {
    detail = `could not measure (${ms.edges} edges): scanning instead`;
  } else if (a.state === "measuring") {
    detail = "timing the edges on the bus…";
  }
  $("meas-num").textContent = mval ? num(mval) : "—";
  $("meas-num").parentElement.classList.toggle("off", !mval);
  $("meas-detail").innerHTML = detail;

  // ---- zone 2: what the Pi really runs, and how far the measurement is from it
  $("pi-num").textContent = real === null ? "—" : real ? num(real) : "OFF";
  $("pi-num").parentElement.classList.toggle("off", !real);
  let diff = "—";
  if (mval && real) {
    const d = mval - real;
    const pct = (100 * d) / real;
    const sign = d >= 0 ? "+" : "−";
    diff = `measured − real: <b class="${Math.abs(pct) > 0.5 ? "far" : ""}">${sign}${num(Math.abs(d))} bit/s `
      + `(${sign}${Math.abs(pct).toFixed(3)} %)</b>`;
  } else if (real) {
    diff = "waiting for the analyzer's measurement";
  }
  if (real && bus && real !== bus) diff += `<br>you asked ${num(bus)} bit/s: the nearest the chip can make`;
  $("diff").innerHTML = diff;

  const st = $("status");
  const lastChange = s.story.find((e) => e[1].startsWith("Analyzer lost the lock"));
  if (!s.links.serial) { st.className = "status bad"; st.innerHTML = "<b>Analyzer not connected</b>"; }
  else if (a.state === "locked") {
    const m = lastChange && lastChange[1].match(/(\d+) error frame/);
    const extra = m ? ` · the last change cost ${m[1]} error frame${m[1] === "1" ? "" : "s"}` : "";
    const lost = lossRate(a.health);
    st.className = lost ? "status locked losing" : "status locked";
    st.innerHTML = lost
      ? `<b>● Locked</b> · <em>losing ${num(Math.round(lost))} frames/s</em>: more traffic than the analyzer can take${extra}`
      : `<b>● Locked</b> · capturing every frame${extra}`;
  } else if (a.state === "measuring") {
    st.className = "status scan";
    st.innerHTML = "<b>◌ Measuring</b>timing the edges on the bus";
  } else if (a.state === "scanning") {
    st.className = "status scan";
    st.innerHTML = `<b>◌ Searching</b>listening at ${a.current ? short(a.current) : "…"}`;
  } else if (a.state === "no_traffic") { st.className = "status"; st.innerHTML = "<b>No traffic</b>nothing on the bus, trying again"; }
  else if (a.state === "unknown_rate") { st.className = "status bad"; st.innerHTML = "<b>Unknown speed</b>there is traffic, but at none of the 9 speeds"; }
  else { st.className = "status"; st.innerHTML = "<b>Waiting</b>for the analyzer"; }

  const t = s.compare.total;
  // No comparison possible when nobody acknowledges the Pi: the REAL_BUS build stays silent, so
  // the Pi never gets an ACK, confirms no frame sent (truth 0) and repeats its frame without end;
  // the analyzer still sees every repeat. Not a fault: say so instead of a red 0 / 0.
  // Mode from the B line, or (dashboard started after the analyzer's boot) from that pattern.
  const noAck = a.mode === "REAL_BUS" || (!a.mode && !t.truth && t.unexpected > 0);
  const box = $("caught-n").closest(".caught");
  const lost = noAck ? 0 : t.missed_locked + t.unexpected;
  box.querySelector(".lbl").textContent = noAck ? "Frames seen" : "Frames caught";
  box.classList.toggle("noack", noAck);
  box.classList.toggle("bad", lost > 0);
  box.classList.toggle("idle", !noAck && !t.truth && !lost);
  if (noAck) {
    $("caught-n").textContent = num(a.frames);
    $("caught-of").textContent = "";
    $("caught-bar").style.width = "0%";
    $("caught-s").innerHTML = `${num(s.fps.seen)} frames/s · <b>no comparison in REAL_BUS mode</b><br>`
      + "the analyzer only listens, so nobody acknowledges the Pi:<br>"
      + "it confirms no frame sent and repeats the same one. Not a fault.";
  } else {
    $("caught-n").textContent = num(t.matched);
    $("caught-of").textContent = ` / ${num(t.truth)}`;
    $("caught-bar").style.width = `${t.truth ? Math.min(100, (100 * t.matched) / t.truth) : 0}%`;
    $("caught-s").textContent = `${num(t.missed_locked)} missed · ${num(t.unexpected)} extra · ${num(s.fps.seen)} frames/s`;
  }

  // dial
  let needleAt = null;
  RATES.forEach((r, i) => {
    const c = a.cells[r] || {};
    let cls = c.result || "";
    let word = WORD[c.result] || "";
    if (a.locked_rate === r) { cls = "LOCKED"; word = "LOCKED"; needleAt = i; }
    else if (a.state === "scanning" && a.current === r) { cls = "testing"; word = "LISTENING"; needleAt = i; }
    const el = $(`tick-${r}`);
    el.className = `tick ${cls}`;
    el.querySelector("em").textContent = word;
  });
  // a locked rate outside the table (e.g. 83.3k) sits between its neighbours, on a log scale
  const ex = $("tick-extra");
  let pos = needleAt === null ? null : (100 * needleAt) / (RATES.length - 1);
  if (a.state === "locked" && !RATES.includes(a.locked_rate) && a.locked_rate) {
    const r = a.locked_rate;
    let i = RATES.findIndex((x) => x > r);
    if (i <= 0) i = r < RATES[0] ? 1 : RATES.length - 1;
    const f = i + Math.log(r / RATES[i]) / Math.log(RATES[i] / RATES[i - 1]);
    pos = (100 * Math.max(0, Math.min(RATES.length - 1, f))) / (RATES.length - 1);
    ex.hidden = false;
    ex.style.left = `${pos}%`;
    ex.querySelector("b").textContent = short(r);
  } else {
    ex.hidden = true;
  }
  const nd = $("needle");
  nd.classList.toggle("park", pos === null);
  if (pos !== null) nd.style.left = `${pos}%`;

  document.querySelectorAll("#keys .key").forEach((k) => {
    k.classList.toggle("on", bus !== null && +k.dataset.rate === bus);
    k.disabled = !piReady;
  });
  $("set-input").disabled = $("set-apply").disabled = !piReady;
}

function setArc(id, value, max, hotFrom) {
  const g = $(id);
  const pct = Math.max(0, Math.min(100, (100 * value) / max));
  const a = g.querySelector(".arc");
  a.style.strokeDashoffset = `${100 - pct}`;
  a.classList.toggle("hot", hotFrom !== undefined && value >= hotFrom);
  g.querySelector(".v").textContent = value === null ? "—" : num(Math.round(value));
}

function renderCar(s) {
  const pi = s.pi;
  piReady = !!(s.links.pi && pi);
  const e = pi ? pi.ecus : {};
  setArc("g-rpm", pi ? e.EMS.rpm : null, 7000, 6000);
  setArc("g-speed", pi ? e.ABS.speed : null, 160);
  $("gear").textContent = !pi ? "—" : e.TCU.gear ? e.TCU.gear : "N";
  $("coolant").textContent = pi ? `${e.EMS.coolant}°` : "—";
  const warn = pi ? e.IPC.warnings || 0 : 0;
  document.querySelectorAll(".lamp").forEach((l) => l.classList.toggle("on", !!(warn & +l.dataset.bit)));

  for (const [k] of ECUS) {
    const v = e[k] || {};
    const el = $(`ecu-${k}`);
    el.className = `ecu ${!pi ? "" : v.silent ? "dead" : v.awake ? "awake" : ""}`;
    const st = el.querySelector(".st");
    let text = !pi ? "—" : v.silent ? "killed" : v.awake ? "awake" : "asleep";
    let warnText = false;
    if (pi && !v.silent && v.awake) {
      if (k === "EMS" && v.corrupt) { text = "says 9000 rpm"; warnText = true; }
      else if (k === "EMS" && v.limp) { text = "limp · rpm capped"; warnText = true; }
      else if (k === "EMS" && v.torque_red) { text = "torque cut"; warnText = true; }
      else if (k === "TCU" && v.limp) { text = "limp · gear 3"; warnText = true; }
      else if (k === "ABS" && v.abs_active) { text = "ABS active"; warnText = true; }
      else if (k === "BCM" && v.chime) { text = "door chime"; warnText = true; }
    }
    st.textContent = text;
    st.classList.toggle("warn", warnText);
    const kill = el.querySelector(".kill");
    kill.textContent = v.silent ? "REVIVE" : "KILL";
    kill.disabled = !piReady;
  }

  const inp = pi ? pi.inputs : {};
  $("sw-ignition").classList.toggle("on", !!inp.ignition);
  $("sw-auto").classList.toggle("on", !!inp.auto);
  $("sw-auto").querySelector("span").innerHTML = `Automatic drive${pi && inp.auto && pi.driver_phase !== "manual" ? `<em>${esc(pi.driver_phase)}</em>` : ""}`;
  $("sw-corrupt").classList.toggle("on", !!(pi && e.EMS.corrupt));
  $("sw-babble").classList.toggle("on", !!(pi && pi.babble));
  document.querySelectorAll(".sw").forEach((b) => { b.disabled = !piReady; });
  $("load").disabled = !piReady;
  if (document.activeElement !== $("load") && pi) { $("load").value = inp.load_fps; $("load-v").textContent = `${inp.load_fps}/s`; }

  for (const [id, key] of [["p-throttle", "throttle"], ["p-brake", "brake"]]) {
    const p = $(id);
    p.classList.toggle("auto", !!inp.auto);
    p.classList.toggle("off", !piReady);
    if (dragging !== p && pi) {
      p.querySelector("i").style.height = `${inp[key]}%`;
      p.querySelector("b").textContent = `${inp[key]}%`;
    }
  }
  document.querySelectorAll(".door").forEach((d) => d.classList.toggle("open", !!((inp.doors || 0) & (1 << +d.dataset.door))));
  $("car").classList.toggle("off", !piReady);
}

function renderCapture(s) {
  const h = s.analyzer.health;
  const cell = (v, name, cls) => `<div class="${cls}"><b>${v}</b>${name}</div>`;
  const z = (v, bad = "bad") => (v ? bad : "");
  $("health").innerHTML = h ? [
    cell(num(h.fifo_ovr), "FIFO overruns", z(h.fifo_ovr)), cell(num(h.ring_drop), "Ring drops", z(h.ring_drop)),
    cell(num(h.link_drop), "Link drops", z(h.link_drop)), cell(h.rec, "REC", z(h.rec, "warn")),
    cell(h.tec, "TEC", z(h.tec, "warn")), cell(num(s.links.bad_lines), "Bad lines", z(s.links.bad_lines)),
  ].join("") : ["FIFO overruns", "Ring drops", "Link drops", "REC", "TEC"].map((n) => cell("—", n, "none")).join("");

  $("story").innerHTML = s.story.length
    ? s.story.map(([t, text, kind]) => `<div class="${kind}"><span>${clock(t)}</span>${esc(text)}</div>`).join("")
    : `<div class="empty">Nothing yet. Switch the ignition on.</div>`;

  const ids = s.compare.ids;
  const bad = ids.reduce((n, r) => n + r.missed_locked + r.unexpected, 0);
  $("ids-sum").textContent = ids.length ? `${ids.length} IDs${bad ? "" : ", all matched"}` : "";
  $("ids-sum").style.color = bad ? "var(--red)" : "";
  if ($("d-ids").open) {
    $("ids").innerHTML = `<tr><th>ID</th><th>Message</th><th>On bus</th><th>Caught</th><th>Missed</th><th>Extra</th><th>Repeats</th></tr>`
      + ids.map((r) => `<tr><td>${r.id}</td><td>${esc(r.name)}</td><td>${num(r.truth)}</td><td>${num(r.matched)}</td>
        <td class="${r.missed_locked ? "bad" : ""}">${r.missed_locked}</td><td class="${r.unexpected ? "bad" : ""}">${r.unexpected}</td>
        <td>${r.repeats}</td></tr>`).join("");
    $("losses").innerHTML = s.compare.losses.map((l) => `${l.age} s ago · ${l.kind === "unexpected" ? "extra" : "missed"} ${l.id} ${esc(l.data)}`).join("<br>");
  }
  if ($("d-frames").open) {
    const rows = (list, truth) => list.slice(0, 18).map((f) => `<tr><td>${truth ? clock(f.t) : (f.t / 1e6).toFixed(3)}</td>
      <td>${f.id}</td><td>${f.data}</td><td>${esc(f.name)}</td><td title="${esc(f.text)}">${esc(f.text)}</td></tr>`).join("");
    $("truth").innerHTML = rows(s.truth, true);
    $("seen").innerHTML = rows(s.seen, false);
  }
}

function render(s) {
  snap = s;
  renderHeader(s);
  renderCar(s);   // sets piReady, used by the bus keys
  renderBus(s);
  renderCapture(s);
}

const source = new EventSource("/events");
source.onmessage = (ev) => render(JSON.parse(ev.data));
source.onerror = () => {
  $("t-analyzer").classList.remove("on");
  $("t-pi").classList.remove("on");
  const st = $("status");
  st.className = "status bad";
  st.innerHTML = "<b>Dashboard server stopped</b>start it again with run.ps1";
};
