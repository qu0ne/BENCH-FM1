// SPDX-License-Identifier: GPL-3.0-only
// BENCH for the M-VAVE FM-1, in the browser (c) 2026 qu0ne. Drives bench.wasm (web/bench_web.c): the panel, the sound,
// the screen, Web MIDI, the flash kept in the browser (IndexedDB), and .syx files the BENCH Librarian also reads.
"use strict";
(() => {
const $ = id => document.getElementById(id);
const BTN = { "OCT-": 0, "OCT+": 1, FX: 2, SEL: 3, ENV: 4, LFO: 5, EDIT: 6, GLO: 7, HOME: 8, SAVE: 9, ARP: 10, SEQ: 11, PLAY: 12, REC: 13 };
const ENC = { SELECT: 0, ALGO: 1, K1: 2, K2: 3, K3: 4, K4: 5, PRESET: 6 };
const FS = 44118, BLK = 128;
let x = null, mem = () => new Uint8Array(x.memory.buffer);
const say = t => { $("status").textContent = t; };

// ---- the flash, kept in this browser
const DB = "bench-play", STORE = "flash", KEY = "nor-v1";
function idb() {
  return new Promise((res, rej) => {
    const r = indexedDB.open(DB, 1);
    r.onupgradeneeded = () => r.result.createObjectStore(STORE);
    r.onsuccess = () => res(r.result);
    r.onerror = () => rej(r.error);
  });
}
async function norLoad() {
  try {
    const db = await idb();
    return await new Promise(res => {
      const q = db.transaction(STORE).objectStore(STORE).get(KEY);
      q.onsuccess = () => res(q.result || null);
      q.onerror = () => res(null);
    });
  } catch (e) { return null; }
}
async function norSave() {
  try {
    const copy = mem().slice(x.bw_nor(), x.bw_nor() + x.bw_nor_size());
    const db = await idb();
    db.transaction(STORE, "readwrite").objectStore(STORE).put(copy, KEY);
  } catch (e) { say("THIS BROWSER WON'T KEEP PATCHES (PRIVATE WINDOW?)"); }
}

// ---- the panel
const held = new Set(), latched = new Set(), btnEl = [];
function press(id, down) {
  if (!x) return;
  x.bw_button(id, down ? 1 : 0);
  btnEl[id] && btnEl[id].classList.toggle("down", down);
}
function button(parent, label, id) {
  const b = document.createElement("div");
  b.className = "btn"; b.textContent = label; btnEl[id] = b;
  const up = () => { if (!latched.has(id) && held.has(id)) { held.delete(id); press(id, false); } };
  b.addEventListener("pointerdown", e => {
    e.preventDefault();
    if (e.shiftKey || e.button === 2) {           // shift / right click: held until clicked again
      if (latched.has(id)) { latched.delete(id); b.classList.remove("latched"); held.delete(id); press(id, false); }
      else { latched.add(id); b.classList.add("latched"); held.add(id); press(id, true); }
      return;
    }
    if (latched.has(id)) { latched.delete(id); b.classList.remove("latched"); held.delete(id); press(id, false); return; }
    held.add(id); press(id, true); b.setPointerCapture(e.pointerId);
  });
  b.addEventListener("pointerup", up);
  b.addEventListener("pointercancel", up);
  b.addEventListener("contextmenu", e => e.preventDefault());
  parent.appendChild(b);
}
function knob(parent, label, n) {
  const w = document.createElement("div"), k = document.createElement("div"), l = document.createElement("div");
  w.className = "enc"; k.className = "knob"; l.textContent = label;
  let ang = 0, y0 = null, acc = 0;
  const turn = c => { if (!x || !c) return; x.bw_encoder(n, c); ang += c * 15; k.style.setProperty("--a", ang + "deg"); };
  k.addEventListener("pointerdown", e => { e.preventDefault(); y0 = e.clientY; acc = 0; k.setPointerCapture(e.pointerId); });
  k.addEventListener("pointermove", e => {
    if (y0 === null) return;
    acc += (y0 - e.clientY); y0 = e.clientY;
    const c = Math.trunc(acc / 8); if (c) { acc -= c * 8; turn(c); }
  });
  const end = () => { y0 = null; };
  k.addEventListener("pointerup", end); k.addEventListener("pointercancel", end);
  k.addEventListener("wheel", e => { e.preventDefault(); turn(e.deltaY < 0 ? 1 : -1); }, { passive: false });
  w.append(k, l); parent.appendChild(w);
}
knob($("encs-l"), "SELECT", ENC.SELECT);
knob($("encs-l"), "PRESET", ENC.PRESET);
knob($("encs-l"), "ALGO", ENC.ALGO);
["K1", "K2", "K3", "K4"].forEach(l => knob($("encs-r"), l, ENC[l]));
["FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"].forEach(l => button($("btns"), l, BTN[l]));
button($("octs"), "OCT-", 0);
button($("octs"), "OCT+", 1);

// the 27 keys, F to G
const keyEl = [], NAMES = ["F", "F#", "G", "G#", "A", "A#", "B", "C", "C#", "D", "D#", "E"];
const keysDown = new Set();
function keyOn(n, on) {
  if (!x || n < 0 || n > 26) return;
  if (on === keysDown.has(n)) return;
  on ? keysDown.add(n) : keysDown.delete(n);
  x.bw_key(n, on ? 1 : 0);
  keyEl[n].classList.toggle("down", on);
}
(function keys() {
  const box = $("keys"), whites = [];
  for (let n = 0; n < 27; n++) if (!NAMES[n % 12].includes("#")) whites.push(n);
  const ww = 100 / whites.length;
  let wi = 0, mouse = false;
  for (let n = 0; n < 27; n++) {
    const k = document.createElement("div"), black = NAMES[n % 12].includes("#");
    k.className = "key " + (black ? "b" : "w");
    if (black) { k.style.left = (wi * ww - ww * 0.32) + "%"; k.style.width = (ww * 0.64) + "%"; }
    else { k.style.left = (wi * ww) + "%"; k.style.width = ww + "%"; wi++; }
    if (NAMES[n % 12] === "C") { const s = document.createElement("span"); s.textContent = "C" + (3 + Math.floor((n + 5) / 12)); k.appendChild(s); }
    k.addEventListener("pointerdown", e => { e.preventDefault(); mouse = true; keyOn(n, true); k.releasePointerCapture && k.releasePointerCapture(e.pointerId); });
    k.addEventListener("pointerenter", () => { if (mouse) keyOn(n, true); });
    k.addEventListener("pointerleave", () => { if (mouse) keyOn(n, false); });
    keyEl[n] = k; box.appendChild(k);
  }
  const allUp = () => { mouse = false; for (const n of [...keysDown]) if (!kbHeld.has(n)) keyOn(n, false); };
  window.addEventListener("pointerup", allUp);
  window.addEventListener("pointercancel", allUp);
})();

// the computer keyboard
const KB = { a: 7, w: 8, s: 9, e: 10, d: 11, f: 12, t: 13, g: 14, y: 15, h: 16, u: 17, j: 18, k: 19, o: 20, l: 21, p: 22, ";": 23, "'": 24 };
const KBTN = { " ": BTN.PLAY, Enter: BTN.SEL, Backspace: BTN.HOME, Tab: BTN.EDIT, z: BTN["OCT-"], x: BTN["OCT+"] };
const kbHeld = new Set();
window.addEventListener("keydown", e => {
  if (!x || e.ctrlKey || e.metaKey || e.altKey || e.target.tagName === "INPUT") return;
  const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
  if (k in KB) { e.preventDefault(); if (!e.repeat) { kbHeld.add(KB[k]); keyOn(KB[k], true); } return; }
  if (k in KBTN) { e.preventDefault(); if (!e.repeat) press(KBTN[k], true); return; }
  const arrows = { ArrowLeft: [ENC.PRESET, -1], ArrowRight: [ENC.PRESET, 1], ArrowUp: [ENC.ALGO, -1], ArrowDown: [ENC.ALGO, 1] };
  if (arrows[k]) { e.preventDefault(); x.bw_encoder(arrows[k][0], arrows[k][1]); }
});
window.addEventListener("keyup", e => {
  if (!x) return;
  const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
  if (k in KB) { kbHeld.delete(KB[k]); keyOn(KB[k], false); }
  if (k in KBTN && !latched.has(KBTN[k])) press(KBTN[k], false);
});
window.addEventListener("blur", () => { for (const n of [...keysDown]) keyOn(n, false); kbHeld.clear(); });

// ---- MIDI in (Web MIDI)
$("midi").onclick = async () => {
  if (!navigator.requestMIDIAccess) return say("THIS BROWSER HAS NO WEB MIDI: USE CHROME OR EDGE");
  try {
    const m = await navigator.requestMIDIAccess();
    const hook = () => { let n = 0; for (const i of m.inputs.values()) { i.onmidimessage = ev => midiIn(ev.data); n++; } say(n ? "MIDI: " + [...m.inputs.values()].map(i => i.name).join(", ") : "MIDI: NO INPUTS FOUND"); };
    m.onstatechange = hook; hook(); $("midi").classList.add("on");
  } catch (e) { say("MIDI WAS NOT ALLOWED"); }
};
function midiIn(d) {
  if (!x || !d.length || d[0] === 0xF0) return;
  x.bw_midi(d[0], d[1] || 0, d[2] || 0);
}

// ---- SysEx: .syx files (the Librarian's format), through bench_sysex.c
function frames(bytes) {
  const out = []; let s = -1;
  for (let i = 0; i < bytes.length; i++) {
    if (bytes[i] === 0xF0) s = i;
    else if (bytes[i] === 0xF7 && s >= 0) { out.push(bytes.slice(s, i + 1)); s = -1; }
  }
  return out;
}
function sxSend(fr) {                                   // one F0 .. F7 message into the FM-1
  const body = fr.subarray(1, fr.length - 1);
  mem().set(body, x.bw_sx_in());
  x.bw_sx_frame(body.length);
}
function sxTake() {                                     // what the FM-1 sent back
  const n = x.bw_sx_out_n(); if (!n) return [];
  const d = mem().slice(x.bw_sx_out(), x.bw_sx_out() + n);
  x.bw_sx_out_clear();
  return frames(d);
}
function patches(frs) {                                 // messages into patches (each in its parts)
  const list = []; let cur = null;
  for (const fr of frs) {
    if (fr[1] !== 0x7D || fr[2] !== 0x42 || fr[3] !== 0x4E || fr[4] !== 0x01) continue;
    if (fr[5] === 0) cur = { name: String.fromCharCode(...fr.slice(8, 18)).trim() || "NO NAME", slot: fr[7], frames: [] };
    if (!cur) continue;
    cur.frames.push(fr);
    if (fr[5] + 1 === fr[6]) { list.push(cur); cur = null; }
  }
  return list;
}
function saveFile(bytes, name) {
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([bytes], { type: "application/octet-stream" }));
  a.download = name; a.click();
}
const clean = s => s.replace(/[^A-Za-z0-9 -]/g, "").trim() || "PATCH";
const join = list => { const all = new Uint8Array(list.reduce((a, f) => a + f.length, 0)); let at = 0; for (const f of list) { all.set(f, at); at += f.length; } return all; };
let restore = null;                                     // a restore waiting for SEL on the FM-1's card

$("backup").onclick = () => {
  if (!x) return;
  sxTake();
  const keep = [];
  for (const s of [64, 65, ...Array(64).keys()]) {
    sxSend(new Uint8Array([0xF0, 0x7D, 0x42, 0x4E, 0x02, s, 0xF7]));
    for (const p of patches(sxTake())) if (p.slot === s) keep.push(...p.frames);
  }
  const all = patches(keep), n = all.filter(p => p.slot < 64).length, sys = all.length - n;
  if (!n) return say("NOTHING SAVED YET: SAVE A PATCH FIRST");
  saveFile(join(keep), "BENCH backup " + new Date().toISOString().slice(0, 10) + ".syx");
  say("SAVED " + n + " PATCH" + (n === 1 ? "" : "ES") + (sys ? " + NAMES AND SETTINGS" : "") + " IN ONE FILE");
};
$("file").onchange = async () => {
  const f = $("file").files[0]; $("file").value = "";
  if (!f || !x) return;
  const list = patches(frames(new Uint8Array(await f.arrayBuffer())));
  const recs = list.filter(p => p.slot < 66);
  if (!list.length) return say("NO BENCH PATCHES IN THAT FILE");
  sxTake();
  if (list.length === 1 && list[0].slot !== 64 && list[0].slot !== 65) {   // one patch: the card asks, SEL loads it
    for (const fr of list[0].frames) sxSend(fr);
    return say("LOADED " + list[0].name + ": PRESS SEL ON THE SCREEN'S CARD, THEN SAVE IT WHERE YOU LIKE");
  }
  const pats = recs.filter(p => p.slot < 64).length;
  restore = recs.sort((a, b) => (b.slot >= 64) - (a.slot >= 64));
  sxSend(new Uint8Array([0xF0, 0x7D, 0x42, 0x4E, 0x03, Math.min(pats, 127), 0xF7]));
  say("RESTORE " + pats + " PATCHES INTO THEIR SLOTS? PRESS SEL TO SAY YES (IT REPLACES WHAT IS THERE)");
};
function restoreStep(msgs) {                            // the FM-1 answered the restore's question (04 1 / 04 0)
  const a = msgs.find(m => m[4] === 0x04);
  if (!a) return;
  const recs = restore; restore = null;
  if (a[5] !== 1) return say("RESTORE: NOTHING CHANGED");
  let ok = 0;
  for (const p of recs) {
    for (const fr of p.frames) sxSend(fr);
    if (sxTake().some(m => m[4] === 0x05 && m[6] === 1)) ok++;
  }
  sxSend(new Uint8Array([0xF0, 0x7D, 0x42, 0x4E, 0x06, 0xF7]));
  sxTake();
  say("RESTORED " + ok + " OF " + recs.length + " RECORDS");
}
function sxPoll() {                                     // FX on SAVE sends a patch: here it becomes a download
  if (!x.bw_sx_out_n()) return;
  const msgs = sxTake();
  if (restore) return restoreStep(msgs);
  for (const p of patches(msgs)) {
    saveFile(join(p.frames), "BENCH " + clean(p.name) + ".syx");
    say("DOWNLOADED " + p.name + " AS A .SYX FILE");
  }
}

// ---- the screen and the lights
const ctx2 = $("lcd").getContext("2d"), img = ctx2.createImageData(240, 240);
function drawFrame() {
  const fb = new Uint16Array(x.memory.buffer, x.bw_fb(), 240 * 240), px = img.data;
  for (let i = 0; i < fb.length; i++) {
    const c = ((fb[i] >> 8) | (fb[i] << 8)) & 0xFFFF;
    px[4 * i] = (c >> 8) & 0xF8; px[4 * i + 1] = (c >> 3) & 0xFC; px[4 * i + 2] = (c << 3) & 0xF8; px[4 * i + 3] = 255;
  }
  ctx2.putImageData(img, 0, 0);
  const lo = x.bw_lights_lo() >>> 0, hi = x.bw_lights_hi() >>> 0;
  for (let i = 0; i < 14; i++) btnEl[i] && btnEl[i].classList.toggle("lit", !!(lo >>> i & 1));
  for (let n = 0; n < 27; n++) {
    const bit = 14 + n, on = bit < 32 ? (lo >>> bit) & 1 : (hi >>> (bit - 32)) & 1;
    keyEl[n].classList.toggle("lit", !!on);
  }
}

// ---- the sound: the engine's blocks at 44.118 kHz, resampled to the browser's rate
let ac = null, t0 = 0, usLast = 300;
const fifo = new Float32Array(16384); let fr = 0, fw = 0, pos = 0;
function fillFifo(need) {
  while (((fw - fr) >> 1) < need) {
    const a = performance.now();
    x.bw_render(usLast);
    usLast = Math.max(1, Math.round((performance.now() - a) * 1000));
    const b = new Float32Array(x.memory.buffer, x.bw_audio(), 2 * BLK);
    for (let i = 0; i < 2 * BLK; i++) fifo[(fw + i) & 16383] = b[i];
    fw += 2 * BLK;
  }
}
function startAudio() {
  try { ac = new AudioContext({ sampleRate: 44100, latencyHint: "interactive" }); } catch (e) { ac = new AudioContext(); }
  const sp = ac.createScriptProcessor(1024, 0, 2), step = FS / ac.sampleRate;
  sp.onaudioprocess = e => {
    const L = e.outputBuffer.getChannelData(0), R = e.outputBuffer.getChannelData(1), n = L.length;
    fillFifo(Math.ceil(n * step) + 4);
    for (let i = 0; i < n; i++) {
      const k = Math.floor(pos), f = pos - k, a = (fr + 2 * k) & 16383, b = (fr + 2 * k + 2) & 16383;
      L[i] = fifo[a] + (fifo[b] - fifo[a]) * f;
      R[i] = fifo[a + 1] + (fifo[b + 1] - fifo[a + 1]) * f;
      pos += step;
    }
    const used = Math.floor(pos); fr += 2 * used; pos -= used;
  };
  sp.connect(ac.destination);
}

// ---- the main loop
let dirtySeen = 0, saveAt = 0;
function loop() {
  const ms = Math.floor(performance.now() - t0);
  x.bw_poll(ms, ms > 1500 ? 1 : 0);                    // (the start screen first, as on the FM-1)
  drawFrame();
  sxPoll();
  const d = x.bw_nor_dirty();
  if (d !== dirtySeen) { dirtySeen = d; saveAt = ms + 1200; }
  if (saveAt && ms > saveAt) { saveAt = 0; norSave(); }
  requestAnimationFrame(loop);
}
$("master").oninput = () => x && x.bw_master(+$("master").value);

async function boot() {
  const [wasm, saved] = await Promise.all([fetch("bench.wasm").then(r => r.arrayBuffer()), norLoad()]);
  const { instance } = await WebAssembly.instantiate(wasm, {});
  x = instance.exports;
  if (saved && saved.length === x.bw_nor_size()) mem().set(saved, x.bw_nor());
  x.bw_init(saved ? 0 : 1);
  dirtySeen = x.bw_nor_dirty();
  x.bw_master(+$("master").value);
  drawFrame();                                         // the start screen (bench_splash)
}
const ready = boot().catch(e => say("COULD NOT START: " + e.message));
$("ver").textContent = "v1.0.0";
$("go").onclick = async () => {
  await ready;
  if (!x) return;
  $("start").remove();
  t0 = performance.now();
  startAudio();
  requestAnimationFrame(loop);
};
window.addEventListener("pagehide", () => { if (x && saveAt) norSave(); });
})();
