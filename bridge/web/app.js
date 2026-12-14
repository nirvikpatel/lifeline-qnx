// Lifeline dashboard: read-only view of the snapshots the bridge pushes every 100 ms over /ws.
// Everything shown comes from the snapshot; rates are counter differences measured in this page.
'use strict';
const $ = (id) => document.getElementById(id);
const ZONES = ['Road ahead', 'Cluster', 'Left mirror', 'Right mirror', 'Infotainment', 'Lap / phone', 'Other', 'Unknown'];
const SOURCES = ['driver', 'vctl', 'fallback_brake'];
const PHASES = ['driver drives', 'Assisted Mode', 'emergency stop', 'stopped (EF)'];
const STATES = ['CALIBRATING', 'MONITORING', 'DISTRACTION_WARNING', 'DROWSINESS_WARNING', 'SLEEP_WARNING',
  'UNRESPONSIVE', 'EMERGENCY_STOP', 'STOPPED'];
const BANNER = {
  CALIBRATING: 'Calibrating: look at the road ahead',
  MONITORING: 'Driver attentive',
  DISTRACTION_WARNING: 'Eyes on the road!',
  DROWSINESS_WARNING: 'Drowsiness detected: take a break',
  SLEEP_WARNING: 'WAKE UP!',
  UNRESPONSIVE: 'Are you OK? Press I\'m OK (Space) or a pedal',
  EMERGENCY_STOP: 'Emergency stop: hazards on, holding the lane, slowing down',
  STOPPED: 'Vehicle stopped: brake hold, doors unlocked, emergency record sent',
};
let last = null, lastAt = 0;

// ---------------------------------------------------------------- sound (Web Audio, 500-2000 Hz)
let audio = null, nextBeep = 0;
$('sound').onclick = () => {
  audio = audio || new (window.AudioContext || window.webkitAudioContext)();
  audio.resume();
  $('sound').textContent = 'Sound on';
};
function beep(freq, dur, when) {
  const o = audio.createOscillator(), g = audio.createGain();
  o.frequency.value = freq; o.type = 'square';
  g.gain.setValueAtTime(0.0001, when);
  g.gain.exponentialRampToValueAtTime(0.15, when + 0.01);
  g.gain.exponentialRampToValueAtTime(0.0001, when + dur);
  o.connect(g).connect(audio.destination); o.start(when); o.stop(when + dur + 0.02);
}
function sound(level) {
  if (!audio || audio.state !== 'running' || !level) return;
  const t = audio.currentTime;
  if (t < nextBeep) return;
  // distinct patterns per level: distraction, drowsiness, urgent, EF active
  if (level === 1) { beep(1000, 0.12, t); nextBeep = t + 0.6; }
  else if (level === 2) { beep(700, 0.2, t); beep(700, 0.2, t + 0.3); nextBeep = t + 1.0; }
  else if (level === 3) { for (let i = 0; i < 3; i++) beep(2000, 0.08, t + i * 0.12); nextBeep = t + 0.45; }
  else { beep(1500, 0.25, t); beep(1000, 0.25, t + 0.3); nextBeep = t + 0.9; }
}

// ---------------------------------------------------------------- canvas helper (crisp on any DPI)
function fit(c) {
  const r = c.getBoundingClientRect(), dpr = window.devicePixelRatio || 1;
  const w = Math.round(r.width * dpr), h = Math.round(r.height * dpr);
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  const g = c.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  return [g, r.width, r.height];
}
function rrect(g, x, y, w, h, r) {
  g.beginPath(); g.moveTo(x + r, y); g.arcTo(x + w, y, x + w, y + h, r); g.arcTo(x + w, y + h, x, y + h, r);
  g.arcTo(x, y + h, x, y, r); g.arcTo(x, y, x + w, y, r); g.closePath();
}

// ---------------------------------------------------------------- road view (car-centred, top-down)
function drawCar(g, ppm, color, o) {
  const w = 1.85 * ppm, l = 4.6 * ppm;
  if (o.beams) { // headlight glow ahead
    const gr = g.createLinearGradient(0, -l / 2, 0, -l / 2 - 14 * ppm);
    gr.addColorStop(0, 'rgba(255,244,214,.16)'); gr.addColorStop(1, 'rgba(255,244,214,0)');
    g.fillStyle = gr; g.beginPath();
    g.moveTo(-w * 0.45, -l / 2); g.lineTo(w * 0.45, -l / 2); g.lineTo(w * 1.3, -l / 2 - 14 * ppm); g.lineTo(-w * 1.3, -l / 2 - 14 * ppm);
    g.fill();
  }
  g.shadowColor = 'rgba(0,0,0,.6)'; g.shadowBlur = 8; g.shadowOffsetY = 3;
  g.fillStyle = color; rrect(g, -w / 2, -l / 2, w, l, 0.45 * ppm); g.fill();
  g.shadowBlur = 0; g.shadowOffsetY = 0;
  g.fillStyle = 'rgba(8,12,18,.78)'; // windscreen, rear window, roof line
  rrect(g, -w / 2 + 0.18 * ppm, -l / 2 + 1.05 * ppm, w - 0.36 * ppm, 0.85 * ppm, 0.2 * ppm); g.fill();
  rrect(g, -w / 2 + 0.22 * ppm, l / 2 - 1.15 * ppm, w - 0.44 * ppm, 0.55 * ppm, 0.2 * ppm); g.fill();
  g.fillStyle = 'rgba(255,255,255,.08)'; rrect(g, -w / 2 + 0.25 * ppm, -l / 2 + 2.0 * ppm, w - 0.5 * ppm, 1.4 * ppm, 0.2 * ppm); g.fill();
  g.fillStyle = color; g.fillRect(-w / 2 - 0.18 * ppm, -l / 2 + 1.25 * ppm, 0.2 * ppm, 0.3 * ppm); // mirrors
  g.fillRect(w / 2 - 0.02 * ppm, -l / 2 + 1.25 * ppm, 0.2 * ppm, 0.3 * ppm);
  g.fillStyle = '#fff6d8'; g.fillRect(-w / 2 + 0.15 * ppm, -l / 2, 0.45 * ppm, 0.12 * ppm); g.fillRect(w / 2 - 0.6 * ppm, -l / 2, 0.45 * ppm, 0.12 * ppm);
  if (o.brake) { g.shadowColor = '#ff3b30'; g.shadowBlur = 14; }
  g.fillStyle = o.brake ? '#ff3b30' : '#7a1d1a';
  g.fillRect(-w / 2 + 0.12 * ppm, l / 2 - 0.16 * ppm, 0.5 * ppm, 0.16 * ppm); g.fillRect(w / 2 - 0.62 * ppm, l / 2 - 0.16 * ppm, 0.5 * ppm, 0.16 * ppm);
  g.shadowBlur = 0;
  if (o.hazard) {
    g.shadowColor = '#ffb020'; g.shadowBlur = 18; g.fillStyle = '#ffb020';
    for (const [x, y] of [[-w / 2, -l / 2 + 0.3 * ppm], [w / 2, -l / 2 + 0.3 * ppm], [-w / 2, l / 2 - 0.3 * ppm], [w / 2, l / 2 - 0.3 * ppm]]) {
      g.beginPath(); g.arc(x, y, 0.28 * ppm, 0, 7); g.fill();
    }
    g.shadowBlur = 0;
  }
}

function drawRoad() {
  const [g, W, H] = fit($('road'));
  g.fillStyle = '#0c1410'; g.fillRect(0, 0, W, H);
  const v = last && last.veh;
  if (!v) { g.fillStyle = '#4b5869'; g.font = '14px system-ui'; g.fillText('vehsim not running', 20, 30); return; }
  const dt = Math.min(0.3, (performance.now() - lastAt) / 1000);
  const sNow = v.road_s + (v.speed_kmh / 3.6) * dt; // extrapolate between 100 ms snapshots for smooth motion
  const ppm = H / 52, carX = W / 2, carY = H - 3.6 * ppm - 18;
  const k = v.curv || 0, he = v.heading_err || 0, off = v.offset || 0;
  const lat = (d) => -off - he * d + 0.5 * k * d * d; // lateral position of the lane centre at distance d (+ = left)
  const X = (d, e) => carX - (lat(d) + e) * ppm, Y = (d) => carY - d * ppm;
  const dMin = -(H - carY) / ppm - 2, dMax = carY / ppm + 2;
  const strip = (e1, e2, fill) => {
    g.fillStyle = fill; g.beginPath();
    for (let d = dMin; d <= dMax; d += 2) g.lineTo(X(d, e1), Y(d));
    for (let d = dMax; d >= dMin; d -= 2) g.lineTo(X(d, e2), Y(d));
    g.fill();
  };
  // grass texture bands that move with the car
  g.fillStyle = '#0f1a13';
  for (let n = Math.floor((sNow + dMin) / 8); n * 8 < sNow + dMax; n++) if (n % 2 === 0) g.fillRect(0, Y(n * 8 - sNow) - 8 * ppm, W, 8 * ppm);
  // Road profile of the configured region: the ego car drives in the outer lane (next to the hard shoulder),
  // two more lanes on the other side. e = lateral position from the ego lane centre, + = left.
  const rd = last.road || { region: 'EU', lane_w: 3.5, sh_w: 2.5, side: -1, shoulder: 1 };
  const lw = rd.lane_w, shW = rd.sh_w, sd = rd.side;
  const eEdge = sd * lw / 2, eShoulder = sd * (lw / 2 + shW), eInner = -sd * (lw / 2 + 2 * lw);
  strip(eShoulder + sd * 1.2, eInner - sd * 1.2, '#1a2026'); // verges
  strip(eEdge, eShoulder, '#20272e');                        // hard shoulder
  strip(eEdge, eInner, '#262e37');                           // carriageway, 3 lanes
  strip(lw / 2, -lw / 2, '#28313a');                         // ego lane slightly lighter
  const line = (e, w, color) => {
    g.strokeStyle = color; g.lineWidth = w; g.beginPath();
    for (let d = dMin; d <= dMax; d += 1) g.lineTo(X(d, e), Y(d)); g.stroke();
  };
  line(eEdge, 3, '#d6dde4'); line(eInner, 2.5, '#d6dde4'); line(eShoulder, 1.5, '#5b6675');
  // dashed lane lines: 3 m dash, 9 m gap, fixed to the road (moves with road_s)
  g.strokeStyle = '#c9d1d9'; g.lineWidth = 2.5;
  for (const e of [-sd * lw / 2, -sd * 1.5 * lw]) {
    for (let s0 = Math.floor((sNow + dMin) / 12) * 12; s0 < sNow + dMax; s0 += 12) {
      g.beginPath();
      for (let d = s0 - sNow; d <= s0 - sNow + 3; d += 0.5) g.lineTo(X(d, e), Y(d));
      g.stroke();
    }
  }
  // delineator posts every 25 m
  g.fillStyle = '#9aa4b2';
  for (let s0 = Math.floor((sNow + dMin) / 25) * 25; s0 < sNow + dMax; s0 += 25)
    for (const e of [eShoulder + sd * 0.6, eInner - sd * 0.6]) g.fillRect(X(s0 - sNow, e) - 2, Y(s0 - sNow) - 4, 4, 8);
  // shoulder label, and the planned path while the Emergency Function moves there
  g.save(); g.translate(X(-4, (eEdge + eShoulder) / 2), Y(-4)); g.rotate(-Math.PI / 2);
  g.fillStyle = '#5b6675'; g.font = '700 11px system-ui'; g.textAlign = 'center';
  g.fillText(`HARD SHOULDER · ${rd.region} ${shW.toFixed(2)} m`, 0, 4); g.restore(); g.textAlign = 'left';
  const vc = last.vctl;
  if (vc && vc.mrm >= 1 && v.speed_kmh > 0.5) {
    g.strokeStyle = 'rgba(45,212,191,.9)'; g.lineWidth = 3; g.setLineDash([8, 6]); g.beginPath();
    const y0 = off, y1 = vc.tgt, span = Math.max(8, Math.min(60, Math.abs(y1 - y0) * 14));
    for (let d = 2.3; d <= span + 30; d += 1) {
      const u = Math.min(1, (d - 2.3) / span), e = y0 + (y1 - y0) * 0.5 * (1 - Math.cos(Math.PI * u));
      g.lineTo(X(d, e), Y(d));
    }
    g.stroke(); g.setLineDash([]);
  }

  // lead vehicle with gap bracket
  if (v.lead && v.lead_gap < 70) {
    const dRear = v.lead_gap + 2.3, dc = dRear + 2.3;
    g.save(); g.translate(X(dc, 0), Y(dc)); drawCar(g, ppm, '#8b95a3', { brake: false }); g.restore();
    if (dRear < dMax) {
      g.strokeStyle = 'rgba(79,140,255,.55)'; g.setLineDash([4, 4]); g.lineWidth = 1.5;
      g.beginPath(); g.moveTo(X(2.3, 0) + 2.2 * ppm, Y(2.3)); g.lineTo(X(dRear, 0) + 2.2 * ppm, Y(dRear)); g.stroke(); g.setLineDash([]);
      g.fillStyle = '#c9d6ea'; g.font = '600 12px ' + 'system-ui';
      g.fillText(`${v.lead_gap.toFixed(0)} m · lead ${v.lead_kmh.toFixed(0)} km/h`, X((2.3 + dRear) / 2, 0) + 2.6 * ppm, Y((2.3 + dRear) / 2));
    }
  }
  // ego car, rotated by the heading error; colour = who commands it
  const blink = v.hazards && (Date.now() % 800 < 400);
  const col = v.source === 2 ? '#f85149' : (v.source === 1 ? '#4f8cff' : '#e6edf3');
  g.save(); g.translate(carX, carY); g.rotate(-he);
  drawCar(g, ppm, col, { brake: v.brake || v.brake_hold, hazard: blink, beams: true });
  g.restore();

  // HUD: speed, set speed, command source
  g.fillStyle = 'rgba(6,9,13,.72)'; rrect(g, 12, 12, 132, 70, 10); g.fill();
  g.fillStyle = '#e6edf3'; g.font = '800 40px system-ui'; g.textBaseline = 'alphabetic';
  g.fillText(v.speed_kmh.toFixed(0), 22, 56);
  const sw = g.measureText(v.speed_kmh.toFixed(0)).width;
  g.font = '12px system-ui'; g.fillStyle = '#8b98a9';
  g.fillText('km/h', 26 + sw, 56);
  g.fillText(`set ${v.set_kmh} km/h`, 22, 74);
  const srcTxt = ['DRIVER', 'vctl', 'fallback_brake'][v.source] || '?';
  const MRM = ['', ' · moving to hard shoulder', ' · on hard shoulder'];
  const phase = last.vctl ? PHASES[last.vctl.phase] + (last.vctl.phase >= 2 ? (MRM[last.vctl.mrm] || '') : '') : 'vctl not running';
  g.font = '700 12px system-ui';
  const t1 = `Command source: ${srcTxt}`, w1 = Math.max(g.measureText(t1).width, g.measureText(phase).width) + 22;
  g.fillStyle = 'rgba(6,9,13,.72)'; rrect(g, W - w1 - 12, 12, w1, 44, 10); g.fill();
  g.fillStyle = col; g.beginPath(); g.arc(W - w1 + 1, 28, 4, 0, 7); g.fill();
  g.fillStyle = '#e6edf3'; g.fillText(t1, W - w1 + 10, 32);
  g.font = '12px system-ui'; g.fillStyle = '#8b98a9'; g.fillText(phase, W - w1 + 10, 48);
  if (v.speed_kmh < 0.5 && (v.brake_hold || v.doors)) {
    const onSh = last.road && Math.abs(v.offset) > last.road.lane_w / 2 + 0.9;
    const t = `STOPPED${onSh ? ' on hard shoulder' : ''}${v.brake_hold ? ' · brake hold' : ''}${v.hazards ? ' · hazards' : ''}${v.doors ? ' · doors unlocked' : ''}`;
    g.font = '700 13px system-ui';
    const tw = g.measureText(t).width + 24;
    g.fillStyle = 'rgba(248,81,73,.9)'; rrect(g, (W - tw) / 2, H - 34, tw, 24, 8); g.fill();
    g.fillStyle = '#fff'; g.fillText(t, (W - tw) / 2 + 12, H - 17);
  }
}

// ---------------------------------------------------------------- supervisor timers with limit lines
function timer(name, value, max, limits) {
  const pct = (x) => Math.min(100, 100 * x / max);
  const hot = limits.some(([v, soft]) => !soft && value >= v);
  return `<div class="timer"><div class="lbl">${name}<b>${(value / 1000).toFixed(1)} s</b></div>
    <div class="track"><div class="fill${hot ? ' hot' : ''}" style="width:${pct(value)}%"></div>
    ${limits.map(([v, soft]) => `<div class="limit${soft ? ' soft' : ''}" style="left:${pct(v)}%"></div>`).join('')}</div>
    <div class="lim_lbl">${limits.map(([v, , l]) => `<span style="left:${pct(v)}%">${l || ''}${(v / 1000).toFixed(1)} s</span>`).join('')}</div></div>`;
}

// ---------------------------------------------------------------- vctl lateness chart
function drawLatency(vc) {
  const [g, W, H] = fit($('lat'));
  g.fillStyle = '#0a0e13'; g.fillRect(0, 0, W, H);
  if (!vc) return;
  const y = (us) => H - 6 - (H - 22) * Math.log10(Math.max(10, us) / 10) / Math.log10(2000); // 10 us .. 20 ms
  g.font = '10px ' + 'Consolas, monospace';
  for (const [t, l] of [[100, '0.1 ms'], [1000, '1 ms']]) {
    g.strokeStyle = '#1c2530'; g.beginPath(); g.moveTo(0, y(t)); g.lineTo(W, y(t)); g.stroke();
    g.fillStyle = '#4b5869'; g.fillText(l, W - 44, y(t) - 3);
  }
  g.strokeStyle = '#f85149'; g.setLineDash([5, 4]); g.beginPath(); g.moveTo(0, y(20000)); g.lineTo(W, y(20000)); g.stroke(); g.setLineDash([]);
  g.fillStyle = '#f85149'; g.fillText('20 ms deadline', 6, y(20000) - 4);
  const n = vc.recent.length, bw = W / n;
  vc.recent.forEach((us, i) => {
    g.fillStyle = us >= 20000 ? '#f85149' : (us >= 2000 ? '#f0b429' : '#2dd4bf');
    g.fillRect(i * bw, y(us), Math.max(1, bw - 1), H - 6 - y(us));
  });
  g.fillStyle = '#4b5869'; g.fillText('last 100 releases (2 s), lateness, log scale', 6, H - 8 > 30 ? 14 : H - 8);
}

// ---------------------------------------------------------------- QNX priority ladder (SVG)
// Rows are ordered by priority; a blocking MsgSend always points up (client -> server of equal or higher
// priority), pulses point down (non-blocking notification from a higher-priority server).
const NODES = { // x = left edge, y = centre
  vehsim: { x: 596, y: 34, role: 'resmgr /dev/lifeline/vehicle · 10 ms', safety: 1 },
  fallback_brake: { x: 290, y: 90, role: 'last-resort stop · watches vctl', safety: 1 },
  vctl: { x: 596, y: 146, role: 'name_attach lifeline/vctl · 20 ms', safety: 1 },
  supervisor: { x: 290, y: 200, role: 'name_attach lifeline/sup · 20 ms', safety: 1 },
  ecall: { x: 596, y: 270, role: 'emergency record → MOCK centre' },
  camrx: { x: 30, y: 300, role: 'TCP :5600 → shm ring /lifeline_frames' },
  dsm_ai: { x: 30, y: 376, role: 'face, eyes, gaze · abilities locked' },
  bridge: { x: 290, y: 420, role: 'this dashboard · read-only' },
};
const NW = 214, NH = 50;
const EDGES = [ // id, path, label lines [x, y, anchor, text, live-rate key]
  { id: 'act', d: 'M703 121 L703 59', lab: [[695, 86, 'end', 'devctl(DCMD_LF_ACTUATE)'], [695, 99, 'end', '', 'act']] },
  { id: 'fb', d: 'M504 82 C 550 82, 560 40, 596 40', lab: [[590, 60, 'end', 'devctl(TAKEOVER)']] },
  { id: 'death', d: 'M596 152 C 520 152, 450 142, 440 115', pulse: 1, lab: [[292, 133, 'start', '_PULSE_CODE_COIDDEATH']] },
  { id: 'req', d: 'M504 200 C 560 200, 610 190, 630 171', lab: [[512, 222, 'start', 'MsgSend(LF_VCTL_REQUEST)'], [512, 235, 'start', '', 'req']] },
  { id: 'stop', d: 'M470 225 C 480 262, 550 270, 596 270', pulse: 1, lab: [[600, 312, 'start', 'MsgDeliverEvent(STOPPED)']] },
  { id: 'frame', d: 'M137 325 L137 351', pulse: 1, lab: [[147, 342, 'start', 'MsgDeliverEvent(FRAME)', 'frame']] },
  { id: 'res', d: 'M230 351 C 250 300, 260 230, 290 212', lab: [[34, 232, 'start', 'MsgSend(LF_DSM_RESULT)'], [34, 245, 'start', '', 'res']] },
  { id: 'get', d: 'M440 395 L440 225', lab: [[448, 362, 'start', 'MsgSend(LF_STATE_GET)'], [448, 375, 'start', '', 'get']] },
];
function svg(tag, attrs, parent) {
  const e = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const k in attrs) e.setAttribute(k, attrs[k]);
  if (parent) parent.appendChild(e);
  return e;
}
const ladder = { nodes: {}, edges: {}, rates: {} };
(function buildLadder() {
  const s = $('ladder');
  // legend (top-left, free area)
  const lg = svg('g', { class: 'legend' }, s);
  svg('path', { d: 'M44 24 L74 24', stroke: '#4f8cff', 'stroke-width': 2, 'stroke-dasharray': '6 8' }, lg);
  svg('text', { x: 82, y: 28 }, lg).textContent = 'MsgSend: blocking, always up the ladder';
  svg('path', { d: 'M44 44 L74 44', stroke: '#2dd4bf', 'stroke-width': 2, 'stroke-dasharray': '2 7' }, lg);
  svg('text', { x: 82, y: 48 }, lg).textContent = 'pulse: non-blocking notification down';
  svg('text', { x: 44, y: 72 }, lg).textContent = '↑ higher priority runs first';
  svg('text', { x: 44, y: 90, fill: '#4b5869' }, lg).textContent = 'teal border = safety path (no network)';
  svg('line', { x1: 330, y1: 338, x2: 810, y2: 338, class: 'iosock' }, s);
  svg('text', { x: 810, y: 352, 'text-anchor': 'end', class: 'iosock_t' }, s).textContent = 'io-sock (network) prio 21';
  for (const e of EDGES) {
    const g = svg('g', { class: 'edge' + (e.pulse ? ' pulse' : '') }, s);
    svg('path', { d: e.d, class: 'base' }, g);
    svg('path', { d: e.d, class: 'flow' }, g);
    for (const [x, y, a, t, rk] of e.lab) {
      const tx = svg('text', { x, y, 'text-anchor': a }, g);
      tx.textContent = t;
      if (rk) { const r = svg('tspan', { class: 'r' }, tx); ladder.rates[rk] = r; }
    }
    ladder.edges[e.id] = g;
  }
  for (const n in NODES) {
    const p = NODES[n], g = svg('g', { class: 'node' + (p.safety ? ' safety' : ''), transform: `translate(${p.x},${p.y - NH / 2})` }, s);
    svg('rect', { class: 'box', width: NW, height: NH }, g);
    svg('circle', { class: 'dot', cx: 12, cy: 13, r: 4 }, g);
    svg('text', { class: 'nm', x: 22, y: 17 }, g).textContent = n;
    const pr = svg('text', { class: 'pr', x: NW - 8, y: 17, 'text-anchor': 'end' }, g);
    const id = svg('text', { class: 'id', x: 10, y: 31 }, g);
    const badge = svg('text', { class: 'id', x: NW - 8, y: 31, 'text-anchor': 'end' }, g);
    const role = svg('text', { class: 'role', x: 10, y: 44 }, g); role.textContent = p.role;
    ladder.nodes[n] = { g, pr, id, role, badge, roleText: p.role, pid: 0, restartAt: -1e9 };
  }
})();

// Rates from counter differences over the last ~1 s.
const hist = [];
function rate(key, get) {
  const a = hist[0], b = hist[hist.length - 1];
  if (!a || !b || b.t === a.t) return null;
  const va = get(a.s), vb = get(b.s);
  if (va == null || vb == null || vb < va) return null;
  return (vb - va) / ((b.t - a.t) / 1000);
}
function updateLadder(s) {
  hist.push({ t: s.t_ms, s }); while (hist.length > 11) hist.shift();
  const now = performance.now();
  for (const p of s.procs || []) {
    const n = ladder.nodes[p.n]; if (!n) continue;
    if (p.pid && n.pid && p.pid !== n.pid) { n.restartAt = now; log('qnx', 'SLM', `restarted ${p.n}: pid ${n.pid} → ${p.pid}`); }
    if (n.pid && n.alive && !p.alive) log('bad', p.n, `terminated: kill(${n.pid}, 0) → ESRCH`);
    n.alive = p.alive; if (p.pid) n.pid = p.pid;
    n.pr.textContent = !p.pid ? '' : p.pol === 'SPORADIC' ? `SPORADIC ${p.prio}→${p.low}` : `${p.pol} ${p.prio}`;
    n.id.textContent = p.pid ? `pid ${p.pid} · uid ${p.uid}` : 'not started';
    if (p.n === 'dsm_ai' && p.pol === 'SPORADIC') n.roleText = `budget ${p.bud_ms} ms per ${p.per_ms} ms · abilities locked`;
    const restarted = now - n.restartAt < 8000;
    n.badge.textContent = p.pid && p.alive ? `up ${fmtUp(p.up_s)}` : '';
    n.role.textContent = !p.pid ? n.roleText : !p.alive ? 'TERMINATED · SLM restarts it' : restarted ? 'restarted by SLM (new pid)' : n.roleText;
    n.role.style.fill = p.pid && !p.alive ? '#f85149' : restarted ? '#f0b429' : '';
    const v = s.veh || {}, vc = s.vctl;
    const active = (p.n === 'vctl' && vc && vc.phase >= 2 && v.source === 1) || (p.n === 'fallback_brake' && v.source === 2);
    n.g.classList.toggle('alive', !!p.alive); n.g.classList.toggle('dead', !!p.pid && !p.alive);
    n.g.classList.toggle('restarted', restarted && !!p.alive); n.g.classList.toggle('active', active);
  }
  const v = s.veh || {}, vc = s.vctl;
  const rRes = rate('res', (x) => x.sup ? x.results : null), rFrame = rate('frame', (x) => x.cam ? x.cam.published : null);
  const rCyc = rate('cyc', (x) => x.vctl ? x.vctl.cycles : null);
  const fmt = (r) => r == null ? '' : ` ${r.toFixed(r < 10 ? 1 : 0)}/s`;
  const on = (id, cond, hot) => { ladder.edges[id].classList.toggle('on', !!cond); ladder.edges[id].classList.toggle('hot', !!hot); };
  const ef = vc && vc.phase >= 2;
  on('act', vc && v.source === 1 && vc.phase >= 1, ef);
  ladder.rates.act.textContent = vc && v.source === 1 && vc.phase >= 1 ? `${fmt(rCyc).trim()}${ef ? ' · EF latched' : ''}` : vc ? 'idle (driver drives)' : '';
  on('fb', v.source === 2, true);
  on('death', v.source === 2, true);
  on('req', vc && vc.req_age_ms >= 0 && vc.req_age_ms < 200, ef);
  ladder.rates.req.textContent = vc && vc.req_age_ms >= 0 && vc.req_age_ms < 200 ? `${fmt(rCyc).trim()} · TimerTimeout 10 ms` : '';
  on('stop', s.state === 'STOPPED', true);
  on('frame', rFrame > 0.5); ladder.rates.frame.textContent = fmt(rFrame);
  on('res', rRes > 0.5); ladder.rates.res.textContent = rRes != null ? `${fmt(rRes).trim()}${s.ai ? ` · ${s.ai.proc_ms} ms per frame` : ''}` : '';
  on('get', s.sup); ladder.rates.get.textContent = s.sup && s.ipc ? `10/s · round trip ${s.ipc.rtt_us.toFixed(0)} µs` : 'no reply';
}
function fmtUp(sec) {
  if (sec < 90) return `${sec.toFixed(0)} s`;
  if (sec < 5400) return `${(sec / 60).toFixed(0)} min`;
  return `${(sec / 3600).toFixed(1)} h`;
}

// ---------------------------------------------------------------- QNX event log
const LOG_MAX = 40, logItems = [];
// at_ms: CLOCK_MONOTONIC time of the event on QNX (default: the current snapshot); shown as local wall time.
function log(cls, proc, html, at_ms) {
  const lag = last && at_ms != null ? last.t_ms - at_ms : 0;
  const d = new Date(Date.now() - lag);
  const t = d.toTimeString().slice(0, 8) + '.' + Math.floor(d.getMilliseconds() / 100);
  logItems.unshift({ t, cls, proc, html });
  if (logItems.length > LOG_MAX) logItems.pop();
  $('log').innerHTML = logItems.map((e) => `<li class="${e.cls}"><span class="t">${e.t}</span>` +
    `<span class="p">${e.proc}</span>${e.html}</li>`).join('');
}
const EV = {
  CALIBRATING: ['', 'supervisor', 'state → <b>CALIBRATING</b> (30 s per-driver forward gaze)'],
  MONITORING: ['good', 'supervisor', 'state → <b>MONITORING</b>'],
  DISTRACTION_WARNING: ['warn', 'supervisor', 'state → <b>DISTRACTION_WARNING</b>'],
  DROWSINESS_WARNING: ['warn', 'supervisor', 'state → <b>DROWSINESS_WARNING</b>'],
  SLEEP_WARNING: ['bad', 'supervisor', 'state → <b>SLEEP_WARNING</b>'],
  UNRESPONSIVE: ['bad', 'supervisor', 'state → <b>UNRESPONSIVE</b>: distinct warning phase'],
  EMERGENCY_STOP: ['bad', 'supervisor', 'state → <b>EMERGENCY_STOP</b>'],
  STOPPED: ['bad', 'supervisor', 'state → <b>STOPPED</b>'],
  calibrated: ['good', 'dsm_ai', 'calibration done'],
  long_distraction: ['warn', 'supervisor', 'gaze off the road for <b>{v} ms</b> → distraction warning'],
  short_distractions: ['warn', 'supervisor', 'off-road total over the 30 s window → warning'],
  microsleep: ['warn', 'supervisor', 'eyes closed <b>{v} ms</b> → microsleep'],
  sleep: ['bad', 'supervisor', 'eyes closed <b>{v} ms</b> → sleep'],
  unresponsive: ['bad', 'supervisor', 'no response to the warning → unresponsive'],
  driver_response: ['good', 'supervisor', 'driver responded (I\'m OK or pedal)'],
  ef_requested: ['qnx', 'supervisor', '<code>MsgSend(lifeline/vctl, LF_VCTL_REQUEST: EF_ENGAGE)</code>'],
  ef_engaged: ['qnx', 'vctl', 'EF latched: <code>devctl(DCMD_LF_ACTUATE)</code> hazards, lane hold, braking, every 20 ms'],
  ef_takeover_by_driver: ['good', 'vctl', 'driver took over'],
  standstill: ['qnx', 'supervisor', 'standstill → <code>MsgDeliverEvent(ecall, LF_PULSE_STOPPED)</code>'],
  vctl_lost: ['bad', 'supervisor', '<code>MsgSend</code> to vctl failed (TimerTimeout 10 ms) → "emergency stop unavailable"'],
  vctl_back: ['good', 'supervisor', '<code>name_open(lifeline/vctl)</code> reconnected'],
  availability: ['warn', 'supervisor', 'monitoring availability changed'],
};
const AVAIL = [
  ['good', 'supervisor', 'driver monitoring <b>available</b>'],
  ['warn', 'supervisor', 'eyes not measurable → <b>degraded: head only</b>'],
  ['bad', 'supervisor', 'no valid AI result → <b>monitoring unavailable</b>; the safety path keeps running'],
];
const seen = new Map(); // event key -> absolute time (s)
let prev = null;
function logEvents(s) {
  if (s.sup && s.events) {
    for (const e of s.events) {
      const abs = s.t_ms / 1000 + e.t_s, key = `${e.name}|${e.value}|${e.detail}`;
      const old = seen.get(key);
      if (old != null && Math.abs(old - abs) < 0.25) continue;
      if (old != null && abs < old) continue;
      seen.set(key, abs);
      let m = EV[e.name] || ['', 'supervisor', e.name];
      if (e.name === 'availability') m = AVAIL[e.detail] || m;
      log(m[0], m[1], m[2].replace('{v}', e.value), abs * 1000);
    }
  }
  if (prev) {
    if (prev.sup && !s.sup) log('bad', 'bridge', '<code>MsgSend(LF_STATE_GET)</code> no reply within TimerTimeout 20 ms');
    if (!prev.sup && s.sup) log('good', 'bridge', '<code>name_open(lifeline/sup)</code> connected');
    const pv = prev.veh, v = s.veh;
    if (pv && v && pv.source !== v.source) {
      if (v.source === 2) log('bad', 'fallback_brake', 'took over: <code>_PULSE_CODE_COIDDEATH</code> on vctl\'s channel → <code>devctl(TAKEOVER)</code>');
      else if (v.source === 1) log('qnx', 'vehsim', 'command source → vctl (credentials checked with <code>ConnectClientInfo</code>)');
      else log('', 'vehsim', 'command source → driver');
    }
    if (pv && v && v.rejected > pv.rejected)
      log('bad', 'vehsim', `rejected ${v.rejected - pv.rejected} forged actuator command(s): <code>ConnectClientInfo</code> uid check → EPERM`);
    if (prev.vctl && s.vctl && s.vctl.misses > prev.vctl.misses) log('bad', 'vctl', `deadline miss (${s.vctl.misses} total)`);
    if (prev.cam && s.cam && prev.cam.connected !== s.cam.connected) log('', 'camrx', s.cam.connected ? 'camera connected' : 'camera disconnected');
  }
  prev = s;
}

// ---------------------------------------------------------------- render
function render(s) {
  const unav = s.sup && s.avail === 2;
  $('state').textContent = s.sup ? s.state.replace(/_/g, ' ') : 'SUPERVISOR NOT RESPONDING';
  $('banner_text').textContent = s.sup ? (BANNER[s.state] || '') + (unav ? ' · driver monitoring unavailable' : '') : '';
  $('statebar').className = !s.sup ? 'unav' : (s.warn ? 'lvl' + s.warn : (unav ? 'unav' : 'lvl0'));
  const si = s.sup ? STATES.indexOf(s.state) : -1;
  document.querySelectorAll('#steps li').forEach((li, i) => { li.className = i === si ? 'now' : (si > 1 && i < si && i > 0 ? 'past' : ''); });
  sound(s.sup ? s.warn : 0);
  $('clock').textContent = `CLOCK_MONOTONIC ${(s.t_ms / 1000).toFixed(1)} s`;
  if (s.os) $('os').textContent = `uname: ${s.os}`;

  const v = s.veh;
  $('drive_info').textContent = v ? `lane offset ${v.offset.toFixed(2)} m · GNSS ${v.lat.toFixed(5)}, ${v.lon.toFixed(5)} (simulated) · ` +
    `step ${v.step ?? '-'}` + (v.rejected ? ` · rejected commands ${v.rejected}` : '') : 'vehsim: no data';

  if (s.sup && s.ai) {
    const a = s.ai, t = s.timers;
    document.querySelectorAll('#zones div').forEach((d) => {
      const on = a.face && +d.dataset.z === a.zone;
      d.className = (d.dataset.z === '5' ? 'wide ' : '') + (on ? 'on' + (a.zone ? ' off-road' : '') : '');
    });
    const tag = $('cam_tag');
    const closed = a.face && a.eye_conf >= 0.5 && (a.eye_l + a.eye_r) / 2 < 0.48;
    tag.textContent = !a.face ? 'no face' : a.calibrating ? 'calibrating' : ZONES[a.zone] + (closed ? ' · eyes closed' : '');
    tag.className = 'cam_tag' + (closed || !a.face ? ' closed' : a.zone ? ' off-road' : '');
    $('cam_meta').textContent = s.cam ? `${s.cam.fps} fps · AI ${a.proc_ms} ms · age ${a.age_ms} ms` : '';
    for (const [id, val] of [['eye_l', a.eye_l], ['eye_r', a.eye_r]]) {
      $(id).style.width = (100 * val) + '%'; $(id).className = val < 0.48 ? 'low' : '';
    }
    const m = (k, val) => `<div><span>${k}</span><b>${val}</b></div>`;
    $('ai').innerHTML = m('Face', a.face ? `conf ${a.face_conf}` : 'not found') + m('Eye conf', a.eye_conf) +
      m('Head yaw / pitch', `${a.yaw}° / ${a.pitch}°`) + m('Head roll', `${a.roll}°`) +
      m('Gaze yaw / pitch', `${a.gaze_yaw}° / ${a.gaze_pitch}°`) + m('Gaze conf', a.gaze_conf) +
      m('AI time / frame', `${a.proc_ms} ms`) + m('Result age', `${a.age_ms} ms`);
    $('timers').innerHTML =
      timer('Gaze off the road', t.off_road, 4000, [[t.off_road_limit, 0, 'warn ']]) +
      timer('Off-road in the last 30 s', t.vats, 12000, [[t.vats_limit, 0, 'warn ']]) +
      timer('Eyes closed', t.eyes_closed, 7000, [[t.microsleep, 1, 'micro '], [t.sleep, 1, 'sleep '], [t.unresp_eyes, 0, 'unresp. ']]) +
      timer('Distinct warning phase → emergency stop', t.phase, 4000, [[t.phase_limit, 0, 'EF ']]);
    document.querySelectorAll('#tt span').forEach((sp) => sp.classList.toggle('on', (s.tt & +sp.dataset.b) !== 0));
  }
  drawLatency(s.vctl);
  if (s.vctl) {
    const c = s.vctl, ms = (us) => us < 0 ? '-' : (us / 1000).toFixed(2) + ' ms';
    $('lat_info').innerHTML = `<div class="big"><span>deadline misses</span><b class="${c.misses ? 'bad' : ''}">${c.misses} of ${c.cycles.toLocaleString('en-US')}</b></div>` +
      `<div><span>last</span><b>${ms(c.last_us)}</b></div><div><span>p50</span><b>${ms(c.p50_us)}</b></div>` +
      `<div><span>p99</span><b>${ms(c.p99_us)}</b></div><div><span>max</span><b>${ms(c.max_us)}</b></div>`;
  } else {
    $('lat_info').innerHTML = '<div class="big"><span>vctl</span><b class="bad">not running</b></div>';
  }
  updateLadder(s);
  logEvents(s);
}

function connect() {
  const ws = new WebSocket(`ws://${location.host}/ws`);
  ws.onopen = () => { $('conn').textContent = 'live from QNX'; $('conn').className = 'pill ok'; };
  ws.onmessage = (m) => { last = JSON.parse(m.data); lastAt = performance.now(); render(last); };
  ws.onclose = () => { $('conn').textContent = 'disconnected, retrying'; $('conn').className = 'pill bad'; setTimeout(connect, 1000); };
}
// The layout is designed for 1920x1080; on a smaller window the whole page is scaled down to fit (no scrolling).
function fitScreen() {
  const z = Math.min(innerWidth / 1920, innerHeight / 1080), b = document.body.style;
  if (z < 0.999) {
    Object.assign(b, { width: '1920px', height: '1080px', minHeight: '0', transform: `scale(${z})`, transformOrigin: '0 0' });
    document.documentElement.style.overflow = 'hidden';
  } else {
    Object.assign(b, { width: '', height: '', minHeight: '', transform: '', transformOrigin: '' });
    document.documentElement.style.overflow = '';
  }
}
addEventListener('resize', fitScreen);
fitScreen();
connect();
(function frame() { drawRoad(); requestAnimationFrame(frame); })();

// Camera preview: newest frame up to 30 times a second, one request at a time (a slow link lowers the rate
// instead of queueing requests).
(function camLoop() {
  const img = new Image();
  let n = 0, t = 0;
  const next = (ms) => setTimeout(() => { t = performance.now(); img.src = `/frame.jpg?n=${n++}`; }, ms);
  img.onload = () => { $('cam').src = img.src; $('cam_none').style.display = 'none'; next(Math.max(0, 33 - (performance.now() - t))); };
  img.onerror = () => { $('cam').removeAttribute('src'); $('cam_none').style.display = ''; next(1000); };
  next(0);
})();
