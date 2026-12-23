#!/usr/bin/env node
// M6 gate: judges the artifacts of tools/m6-check.mjs (build/logs/m6/) and the sources of the keyboard / mouse scheme.
// Exit 0 when every check passes. Run node tools/m6-check.mjs first (again after any rebuild).

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'm6');
const EXE = path.join(ROOT, 'build', 'native', 'opga-recomp.exe');
const results = [];
const check = (name, ok, detail = '') => results.push({ name, ok: !!ok, detail });
const read = (p) => (fs.existsSync(p) ? fs.readFileSync(p, 'utf8') : '');
const mtime = (p) => (fs.existsSync(p) ? fs.statSync(p).mtimeMs : 0);

// --- freshness -----------------------------------------------------------------------------------------------------
const summary = fs.existsSync(path.join(OUT, 'summary.json')) ? JSON.parse(read(path.join(OUT, 'summary.json'))) : null;
const sources = ['runtime/src/hle/opga/pad.cpp', 'runtime/src/input_mapping.cpp', 'runtime/src/settings_overlay.cpp', 'runtime/src/input_bindings.cpp'].map((p) => path.join(ROOT, p));
check('m6-check artifacts exist', summary && fs.existsSync(path.join(OUT, 'run1.log')) && fs.existsSync(path.join(OUT, 'run2.log')), 'run node tools/m6-check.mjs');
check('exe is newer than the input sources', sources.every((s) => mtime(EXE) >= mtime(s)), 'rebuild: tools/build.ps1 -Stage compile');
check('artifacts are from the current exe and check script', summary && summary.exeMtimeMs === mtime(EXE) && mtime(path.join(OUT, 'summary.json')) >= mtime(path.join(ROOT, 'tools', 'm6-check.mjs')),
  're-run node tools/m6-check.mjs');

// --- log parsing ---------------------------------------------------------------------------------------------------
// Splits a run log into windows, one per scripted input: { what, t, lines[] } up to the next input.
function windows(log) {
  const out = [];
  let cur = { what: '(start)', t: 0, lines: [] };
  for (const line of log.split(/\r?\n/)) {
    const m = line.match(/PAD: input script (\S+) at ([\d.]+) s/);
    if (m) { out.push(cur); cur = { what: m[1], t: Number(m[2]), lines: [] }; continue; }
    cur.lines.push(line);
  }
  out.push(cur);
  return out;
}
const pads = (w) => w.lines.map((l) => l.match(/PADRead port 0 at 0x[0-9A-F]+ = ((?:[0-9A-F]{2} ){12})/)).filter(Boolean).map((m) => m[1].trim().split(' ').map((h) => parseInt(h, 16)));
const games = (w) => w.lines.map((l) => l.match(/PAD: game input port 0 = 0x([0-9A-F]{8})/)).filter(Boolean).map((m) => parseInt(m[1], 16));
const s8 = (b) => (b > 127 ? b - 256 : b);

// Expected per input: a predicate on one guest PADStatus readback, and the game's decoded bits.
const btn = (mask) => (p) => ((p[0] << 8) | p[1]) === mask;
const EXPECT = {
  KEY_W: [(p) => s8(p[3]) >= 100, 0x80], KEY_A: [(p) => s8(p[2]) <= -100, 0x200],
  KEY_S: [(p) => s8(p[3]) <= -100, 0x100], KEY_D: [(p) => s8(p[2]) >= 100, 0x400],
  MOUSE_LEFT: [btn(0x0100), 0x8000], MOUSE_RIGHT: [btn(0x0200), 0x10000], KEY_F: [btn(0x0400), 0x20000],
  KEY_Space: [btn(0x0800), 0x40000], KEY_Q: [(p) => btn(0x0040)(p) && p[6] === 0xFF, 0x100010],
  KEY_E: [(p) => btn(0x0020)(p) && p[7] === 0xFF, 0x200020], KEY_Tab: [btn(0x0010), 0x80000],
  KEY_Return: [btn(0x1000), 0x40], KEY_Escape: [btn(0x1000), 0x40],
  KEY_Up: [btn(0x0008), 0x1], KEY_Down: [btn(0x0004), 0x2], KEY_Left: [btn(0x0001), 0x4], KEY_Right: [btn(0x0002), 0x8],
  WHEEL_UP: [btn(0x0008), 0x1], WHEEL_DOWN: [btn(0x0004), 0x2],
  DRAG_4_0: [(p) => s8(p[4]) === 127, 0x4000], 'DRAG_0_-4': [(p) => s8(p[5]) === 127, 0x800],
  'DRAG_-4_0': [(p) => s8(p[4]) === -127, 0x2000], DRAG_0_4: [(p) => s8(p[5]) === -127, 0x1000],
  KEY_I: [(p) => s8(p[5]) >= 100, 0x800], KEY_J: [(p) => s8(p[4]) <= -100, 0x2000],
  KEY_K: [(p) => s8(p[5]) <= -100, 0x1000], KEY_L: [(p) => s8(p[4]) >= 100, 0x4000],
};
const isIdle = (p) => p.slice(0, 8).every((b) => b === 0);

// --- run 1: bindings -----------------------------------------------------------------------------------------------
const w1 = windows(read(path.join(OUT, 'run1.log'))).filter((w) => w.what !== '(start)');
const scheme = w1.filter((w) => w.t < 38);
check('run 1 ran every scripted input', w1.length === 33, `${w1.length} inputs logged, expected 33`);
for (const w of scheme) {
  if (w.what === 'MOUSE_MIDDLE') {
    check('middle mouse button alone presses nothing', pads(w).every(isIdle) && games(w).every((g) => g === 0), `${pads(w).length} readbacks`);
    continue;
  }
  const e = EXPECT[w.what];
  if (!e) { check(`run 1 ${w.what} has an expectation`, false); continue; }
  const p = pads(w), g = games(w);
  const okPad = p.some(e[0]), okGame = g.some((x) => x === e[1]), released = p.length > 0 && isIdle(p[p.length - 1]);
  check(`run 1 ${w.what}: guest PADStatus, game input 0x${e[1].toString(16)}, released`, okPad && okGame && released,
    `readbacks ${p.length}, game ${g.map((x) => '0x' + x.toString(16)).join(' ')}`);
}
const wheelUp = scheme.find((w) => w.what === 'WHEEL_UP');
check('one wheel notch is one D-pad press', wheelUp && pads(wheelUp).filter((p) => !isIdle(p)).length === 1);
const blocked = w1.filter((w) => w.t >= 38 && w.t < 43);
check('F10 overlay: left mouse, Space and the closing Esc reach neither PADStatus nor the game',
  blocked.length === 4 && blocked.every((w) => pads(w).every(isIdle) && games(w).every((g) => g === 0)), blocked.map((w) => w.what).join(' '));
const after = w1.find((w) => w.t >= 43);
check('left mouse works again after Esc closed the overlay', after && pads(after).some(btn(0x0100)) && games(after).includes(0x8000));

// --- run 2: the game acts on it ------------------------------------------------------------------------------------
const w2 = windows(read(path.join(OUT, 'run2.log')));
const at = (what, t) => w2.find((w) => w.what === what && Math.abs(w.t - t) < 1);
const has = (w, re) => w && w.lines.some((l) => re.test(l));
check('run 2: every input was decoded by the game', w2.filter((w) => w.what !== '(start)').every((w) => {
  const e = EXPECT[w.what];
  return e && games(w).includes(e[1]);
}), w2.filter((w) => w.what !== '(start)').map((w) => `${w.what}@${w.t}`).join(' '));
check('left mouse on NO at the memory-card prompt checks the card again', has(at('MOUSE_LEFT', 8), /CARD: mount slot A/));
check('Left + left mouse cancels: no more card checks', w2.filter((w) => w.t >= 13).every((w) => !has(w, /CARD: mount slot A/)));
check('Esc (START) after the logo starts the opening movie', has(at('KEY_Escape', 34), /dvd read #\d+ \/movie\/oga2op\.sfd/));

// Screenshot comparison: mean absolute difference of the RGB channels (PNG decoded here, no dependencies).
function decodePng(file) {
  const d = fs.readFileSync(file);
  let i = 8, w = 0, h = 0, ct = 0;
  const idat = [];
  while (i < d.length) {
    const n = d.readUInt32BE(i), type = d.toString('ascii', i + 4, i + 8), c = d.subarray(i + 8, i + 8 + n);
    if (type === 'IHDR') { w = c.readUInt32BE(0); h = c.readUInt32BE(4); ct = c[9]; }
    if (type === 'IDAT') idat.push(c);
    i += 12 + n;
  }
  const bpp = ct === 6 ? 4 : 3, stride = w * bpp, raw = zlib.inflateSync(Buffer.concat(idat)), px = Buffer.alloc(h * stride);
  for (let y = 0; y < h; y++) {
    const f = raw[y * (stride + 1)], src = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    for (let x = 0; x < stride; x++) {
      const a = x >= bpp ? px[y * stride + x - bpp] : 0, b = y > 0 ? px[(y - 1) * stride + x] : 0, c = x >= bpp && y > 0 ? px[(y - 1) * stride + x - bpp] : 0;
      let v = src[x];
      if (f === 1) v += a; else if (f === 2) v += b; else if (f === 3) v += (a + b) >> 1;
      else if (f === 4) { const pp = a + b - c, pa = Math.abs(pp - a), pb = Math.abs(pp - b), pc = Math.abs(pp - c); v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
      px[y * stride + x] = v & 0xFF;
    }
  }
  return { w, h, bpp, px };
}
// Compares 32 x 32 pixel block averages between the title bar and the help line, so animated water and the scrolling
// help text count for little and a moved view (islands, menu highlight) counts.
function diff(a, b) {
  const fa = path.join(OUT, `run2_${a}.png`), fb = path.join(OUT, `run2_${b}.png`);
  if (!fs.existsSync(fa) || !fs.existsSync(fb)) return -1;
  const A = decodePng(fa), B = decodePng(fb);
  if (A.w !== B.w || A.h !== B.h) return -1;
  const S = 32, y0 = Math.floor(A.h * 0.12), y1 = Math.floor(A.h * 0.85);
  let sum = 0, n = 0;
  for (let by = y0; by + S <= y1; by += S) for (let bx = 0; bx + S <= A.w; bx += S) for (let k = 0; k < 3; k++) {
    let sa = 0, sb = 0;
    for (let y = by; y < by + S; y++) for (let x = bx; x < bx + S; x++) {
      sa += A.px[(y * A.w + x) * A.bpp + k]; sb += B.px[(y * B.w + x) * B.bpp + k];
    }
    sum += Math.abs(sa - sb) / (S * S); n++;
  }
  return sum / n;
}
const still = diff(80, 82), panned = diff(82, 88), menu = diff(52.5, 54.5);
check('Sea Map: the middle-button drag pans the view (screenshots 82 s vs 88 s differ far more than 80 s vs 82 s, before it)', panned > 4 && panned > 3 * still,
  `drag ${panned.toFixed(2)}, before the drag ${still.toFixed(2)}`);
check('main menu: wheel down and wheel up move the cursor (screenshots 52.5 s vs 54.5 s differ)', menu > 1, `diff ${menu.toFixed(2)}`);

// --- sources and docs ----------------------------------------------------------------------------------------------
const mapping = read(path.join(ROOT, 'runtime', 'src', 'input_mapping.cpp'));
for (const [k, v] of [['Mouse(SDL_BUTTON_LEFT)', 'A'], ['Mouse(SDL_BUTTON_RIGHT)', 'B'], ['Key(SDL_SCANCODE_F)', 'X'], ['Key(SDL_SCANCODE_SPACE)', 'Y'],
  ['Key(SDL_SCANCODE_TAB)', 'Z'], ['Key(SDL_SCANCODE_Q)', 'L'], ['Key(SDL_SCANCODE_E)', 'R'], ['Key(SDL_SCANCODE_RETURN)', 'Start']]) {
  check(`input_mapping.cpp: ${v} is ${k} by default`, mapping.includes(`set(Control::${v}, ${k}`));
}
check('input_mapping.cpp: the middle mouse button is on no control (the game has no lock-on)', !/set\(Control::\w+, [^;]*Mouse\(SDL_BUTTON_MIDDLE\)/.test(mapping));
check('settings overlay feeds the keyboard and mouse bindings', /InputMapping::OnEvent\(ev->sdl\)/.test(read(path.join(ROOT, 'runtime', 'src', 'settings_overlay.cpp'))));
check('README has the Controls table', /\*\*Controls: [\s\S]*Left mouse button \| A/.test(read(path.join(ROOT, 'README.md'))));
const status = read(path.join(ROOT, 'STATUS.md'));
const m6 = status.split(/\r?\n/).find((l) => /^\|\s*M6\s*\|/.test(l)) || '';
check('STATUS.md M6 row is done', /\|\s*done\s*\|/.test(m6), m6.slice(0, 120));

let failed = 0;
for (const r of results) {
  if (!r.ok) failed++;
  console.log(`${r.ok ? 'PASS' : 'FAIL'}  ${r.name}${r.detail ? `  (${r.detail})` : ''}`);
}
console.log(`[m6-gate] ${results.length - failed}/${results.length} checks pass`);
process.exit(failed ? 1 : 0);
