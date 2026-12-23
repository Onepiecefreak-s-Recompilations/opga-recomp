// Matches Unlimited Cruise 1 (ROUPAF) main.dol functions and data references to Unlimited Cruise 2 (RIUPAF).
//
// Both games are built on the same Ganbarion engine and RVL SDK, so most functions are byte-identical once the
// address-bearing fields are masked: bl/b targets, lis immediates, and the low halves paired with them
// (addi/ori/loads/stores off a lis register, r13 (SDA) or r2 (SDA2)).
//   1. functions whose masked bytes are unique in both DOLs pair up (exact),
//   2. pairs propagate through the call graph: bl at the same instruction index of two paired, equal-length
//      functions pairs the two callees (call),
//   3. data: every address-bearing instruction of a paired function gives a UC1 -> UC2 vote for the address it
//      forms (r13/r2 + simm, lis hi + lo). A data address maps when its votes agree.
// A UC1 address then maps to UC2 as: function start -> partner start; inside a paired function of equal
// length -> same offset in the partner; data -> majority vote.
//
// Copied 2026-12-12 from the UC2 recompilation's tools/uc1-uc2-match.mjs (its initial commit 7b7cacc) and made
// generic: side "uc1" is game A and side "uc2" is game B, and every input is a flag.
// usage: node tools/dol-match.mjs --uc1-dol A.dol --uc1-funcs A/ghidra_functions.txt --uc2-dol B.dol
//          --uc2-funcs B/ghidra_functions.txt [--uc1-sda r13,r2] [--uc2-sda r13,r2] [--out map.json] [--query a,b,...]
// stderr: {"uc1": A functions, "uc2": B functions, "paired", "exact", "call", "dataAddrs"}. Pairs are a lower bound
// (a function pairs only through a unique masked hash or the call graph). Any result is a candidate for Ghidra.
// SDA defaults are UC1 / UC2; for OPUA pass 80450a40,80453380, for OPGA 803ffda0,80400fc0 (only the data votes use them).
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const argv = process.argv.slice(2);
const opt = k => { const i = argv.indexOf(k); return i >= 0 ? argv[i + 1] : undefined; };
const uc1Dol = opt('--uc1-dol') ?? path.resolve(root, '../../../one_piece_unlimited_cruise_1/data/extract/DATA/sys/main.dol');
const uc2Dol = opt('--uc2-dol') ?? path.resolve(root, '../../../one_piece_unlimited_cruise_2/data/extract/DATA/sys/main.dol');

function loadDol(file) {
  const b = fs.readFileSync(file);
  const secs = [];
  for (let i = 0; i < 18; i++) {
    const off = b.readUInt32BE(i * 4), addr = b.readUInt32BE(0x48 + i * 4), size = b.readUInt32BE(0x90 + i * 4);
    if (size) secs.push({ off, addr, size, text: i < 7 });
  }
  const read = a => { for (const s of secs) if (a >= s.addr && a + 4 <= s.addr + s.size) return b.readUInt32BE(s.off + a - s.addr); return null; };
  const isText = a => secs.some(s => s.text && a >= s.addr && a < s.addr + s.size);
  return { read, isText, secs };
}
function loadFuncs(file, dol) {
  const starts = [...new Set(fs.readFileSync(file, 'utf8').split('\n').map(l => l.trim().split(/\s+/)[0]).filter(Boolean)
    .map(a => parseInt(a, 16)).filter(a => dol.isText(a)))].sort((x, y) => x - y);
  const funcs = [];
  for (let i = 0; i < starts.length; i++) {
    const s = starts[i];
    let e = i + 1 < starts.length ? starts[i + 1] : s + 4;
    const sec = dol.secs.find(x => x.text && s >= x.addr && s < x.addr + x.size); if (e > sec.addr + sec.size) e = sec.addr + sec.size;
    const words = []; for (let a = s; a < e; a += 4) words.push(dol.read(a) >>> 0);
    while (words.length > 1 && words[words.length - 1] === 0) words.pop(); // alignment padding
    funcs.push({ s, words });
  }
  return funcs;
}

const sx = v => (v & 0x8000 ? v - 0x10000 : v);
// Per instruction: masked word, bl target (absolute) and formed data address, in one pass.
function analyse(f) {
  const lisVal = new Map(); const masked = []; const calls = []; const refs = [];
  f.words.forEach((w, i) => {
    const op = w >>> 26, rD = (w >>> 21) & 31, rA = (w >>> 16) & 31, imm = w & 0xffff;
    let m = w, ref = null;
    if (op === 18) { // b/bl/ba
      const li = (w & 0x03fffffc) << 6 >> 6; const aa = w & 2;
      calls[i] = ((aa ? 0 : f.s + i * 4) + li) >>> 0; m = w & 0xfc000003;
    } else if (op === 15) { // addis / lis
      if (rA === 0) lisVal.set(rD, imm << 16); else lisVal.delete(rD);
      m = w & 0xffff0000;
    } else {
      const memOp = (op >= 32 && op <= 55) || op === 56 || op === 57 || op === 60 || op === 61;
      const immOp = op === 14 || op === 24 || memOp; // addi, ori, d-form load/store, psq
      if (immOp && (rA === 13 || rA === 2 || (op !== 24 && rA !== 0 && lisVal.has(rA)) || (op === 24 && lisVal.has(rD === rA ? rA : (w >>> 21) & 31)))) {
        if (op === 24) { const rs = (w >>> 21) & 31; if (lisVal.has(rs)) ref = (lisVal.get(rs) | imm) >>> 0; }
        else if (rA === 13 || rA === 2) ref = { base: rA, off: sx(imm) };
        else ref = (lisVal.get(rA) + sx(imm)) >>> 0;
        m = memOp && (op === 56 || op === 57 || op === 60 || op === 61) ? w & 0xfffff000 : w & 0xffff0000;
      }
      // the destination of anything but lis is no longer a lis half
      const writesRD = (op >= 32 && op <= 35) || (op >= 40 && op <= 43) || op === 46 || op === 14 || op === 31 || op === 21 || op === 20 || op === 28 || op === 29 || op === 7 || op === 8 || op === 12 || op === 13;
      if (op === 24 || op === 25 || op === 28 || op === 29 || op === 26 || op === 27) lisVal.delete(rA); // ori/oris/andi/xori write rA
      else if (writesRD) lisVal.delete(rD);
      if (op === 31) lisVal.delete(rA);
      if (op === 18 && (w & 1)) lisVal.clear();
    }
    if (op === 16 && (w & 1)) lisVal.clear();
    masked.push(m >>> 0); refs[i] = ref;
  });
  f.masked = masked; f.calls = calls; f.refs = refs;
  f.hash = masked.length + ':' + Buffer.from(Uint32Array.from(masked).buffer).toString('base64');
}

const uc1 = loadDol(uc1Dol), uc2 = loadDol(uc2Dol);
const f1 = loadFuncs(opt('--uc1-funcs'), uc1);
const f2 = loadFuncs(opt('--uc2-funcs'), uc2);
f1.forEach(analyse); f2.forEach(analyse);
const by1 = new Map(f1.map(f => [f.s, f])), by2 = new Map(f2.map(f => [f.s, f]));
const group = fs => { const m = new Map(); for (const f of fs) { const a = m.get(f.hash); a ? a.push(f) : m.set(f.hash, [f]); } return m; };
const g1 = group(f1), g2 = group(f2);

const pair = new Map(); const rpair = new Map(); const how = new Map();
const link = (a, b, h) => { if (pair.has(a.s) || rpair.has(b.s)) return false; pair.set(a.s, b.s); rpair.set(b.s, a.s); how.set(a.s, h); return true; };
for (const [h, a] of g1) { const b = g2.get(h); if (a.length === 1 && b?.length === 1 && a[0].words.length > 2) link(a[0], b[0], 'exact'); }
// Groups of identical functions that appear in the same order in both DOLs (e.g. n copies of a template): pair in order.
for (const [h, a] of g1) { const b = g2.get(h); if (b && a.length === b.length && a.length > 1 && a[0].words.length > 4) a.forEach((x, i) => link(x, b[i], 'exact-ordered')); }
// Call-graph propagation.
for (let changed = true; changed;) {
  changed = false;
  for (const [s1, s2] of [...pair]) {
    const a = by1.get(s1), b = by2.get(s2); if (a.words.length !== b.words.length) continue;
    a.calls.forEach((t1, i) => {
      const t2 = b.calls[i]; if (t1 === undefined || t2 === undefined) return;
      const c1 = by1.get(t1), c2 = by2.get(t2); if (!c1 || !c2) return;
      if (!pair.has(t1) && !rpair.has(t2) && (c1.hash === c2.hash || Math.abs(c1.words.length - c2.words.length) <= 2)) changed = link(c1, c2, 'call') || changed;
    });
  }
}
// Data votes from paired equal-length functions (also from "near" pairs where both lengths match).
const sda = (k, d) => { const v = opt(k); if (!v) return d; const [r13, r2] = v.split(',').map(h => parseInt(h, 16)); return { 13: r13, 2: r2 }; };
const sdaBase = { 1: sda('--uc1-sda', { 13: 0x8068FEA0, 2: 0x806939A0 }), 2: sda('--uc2-sda', { 13: 0x8069D360, 2: 0x806A0EA0 }) };
const ea = (r, game) => (typeof r === 'number' ? r : (sdaBase[game][r.base] + r.off) >>> 0);
const votes = new Map();
for (const [s1, s2] of pair) {
  const a = by1.get(s1), b = by2.get(s2); if (a.words.length !== b.words.length) continue;
  a.refs.forEach((r1, i) => {
    const r2 = b.refs[i]; if (!r1 || !r2) return;
    const x = ea(r1, 1), y = ea(r2, 2);
    let v = votes.get(x); if (!v) votes.set(x, v = new Map()); v.set(y, (v.get(y) ?? 0) + 1);
  });
}
const dataMap = new Map();
for (const [x, v] of votes) {
  const best = [...v].sort((p, q) => q[1] - p[1]); const tot = best.reduce((n, e) => n + e[1], 0);
  dataMap.set(x, { to: best[0][0], n: best[0][1], of: tot, alt: best.slice(1, 3) });
}
// containing function in UC1
const sorted1 = f1.map(f => f.s);
const contain = a => { let lo = 0, hi = sorted1.length - 1, r = -1; while (lo <= hi) { const m = (lo + hi) >> 1; if (sorted1[m] <= a) { r = m; lo = m + 1; } else hi = m - 1; } return r < 0 ? null : f1[r]; };
const hx = v => v.toString(16).padStart(8, '0');
function map(a) {
  const r = mapByFunction(a);
  if (r.to || !uc1.isText(a)) return r;
  // a code address that paired functions form with lis/addi (a callback or a condition-table entry)
  const d = dataMap.get(a);
  if (d && d.n === d.of) return { from: hx(a), kind: 'code-ptr', to: hx(d.to), why: `code pointer formed by paired functions, ${d.n}/${d.of} votes (${r.why})`, sure: true };
  return r;
}
function mapByFunction(a) {
  if (uc1.isText(a)) {
    const f = contain(a); if (!f) return { from: hx(a), kind: 'code', to: null, why: 'no UC1 function' };
    const off = a - f.s; const p = pair.get(f.s);
    if (p === undefined) return { from: hx(a), kind: 'code', to: null, why: `UC1 fn ${hx(f.s)}+${off.toString(16)} unpaired` };
    const g = by2.get(p);
    if (off === 0) return { from: hx(a), kind: 'func', to: hx(p), why: `${how.get(f.s)} UC1 ${hx(f.s)} (${f.words.length} ins) = UC2 ${hx(p)} (${g.words.length} ins)` };
    if (f.words.length !== g.words.length) return { from: hx(a), kind: 'code', to: null, why: `inside UC1 ${hx(f.s)}+${off.toString(16)}; partner ${hx(p)} differs in length` };
    return { from: hx(a), kind: 'code', to: hx(p + off), why: `inside ${how.get(f.s)} pair UC1 ${hx(f.s)} = UC2 ${hx(p)}, +0x${off.toString(16)}` };
  }
  const d = dataMap.get(a);
  if (d) return { from: hx(a), kind: 'data', to: hx(d.to), why: `${d.n}/${d.of} votes${d.alt.length ? ' alt ' + d.alt.map(e => hx(e[0]) + 'x' + e[1]).join(',') : ''}`, sure: d.n === d.of && d.n >= 1 };
  // bracketed: the nearest unanimous neighbours below and above (within 0x1000) shift by the same delta, so the
  // section between them moved as one block
  let lo = null, hi = null;
  for (const [x, v] of dataMap) {
    if (v.n !== v.of) continue;
    if (x < a && a - x < 0x1000 && (!lo || x > lo.x)) lo = { x, v };
    if (x > a && x - a < 0x1000 && (!hi || x < hi.x)) hi = { x, v };
  }
  if (lo && hi && lo.v.to - lo.x === hi.v.to - hi.x) {
    const dl = lo.v.to - lo.x;
    return { from: hx(a), kind: 'data', to: hx((a + dl) >>> 0), why: `bracketed by ${hx(lo.x)} and ${hx(hi.x)}, both +0x${dl.toString(16)}`, sure: true };
  }
  // nearest voted neighbour (same object, field offset)
  let best = null; for (const [x, v] of dataMap) { const dd = a - x; if (dd > 0 && dd < 0x40 && v.n === v.of && (!best || dd < best.dd)) best = { x, dd, v }; }
  if (best) return { from: hx(a), kind: 'data', to: hx(best.v.to + best.dd), why: `base ${hx(best.x)}+0x${best.dd.toString(16)} (${best.v.n} votes)`, sure: false };
  return { from: hx(a), kind: 'data', to: null, why: 'no votes' };
}

const stats = { uc1: f1.length, uc2: f2.length, paired: pair.size, exact: [...how.values()].filter(h => h.startsWith('exact')).length, call: [...how.values()].filter(h => h === 'call').length, dataAddrs: dataMap.size };
const qf = opt('--query-file');
const q = qf ? fs.readFileSync(path.resolve(qf), 'utf8') : opt('--query');
if (q) {
  for (const a of q.split(/[,\s]+/).filter(Boolean)) console.log(JSON.stringify(map(parseInt(a, 16))));
} else {
  console.error(JSON.stringify(stats));
}
const out = opt('--out');
if (out) {
  const o = { stats, funcs: Object.fromEntries([...pair].map(([a, b]) => [hx(a), hx(b)])), data: Object.fromEntries([...dataMap].map(([a, d]) => [hx(a), [hx(d.to), d.n, d.of]])) };
  fs.writeFileSync(path.resolve(out), JSON.stringify(o));
}
export { map };
