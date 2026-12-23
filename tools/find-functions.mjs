// Function starts of a main.dol from its own code, for a release without an analysed Ghidra program. Writes the
// `<addr8> FUN_<addr8>` list the other tools read as projects/<id>/ghidra_functions.txt.
//   1. every bl target in text, and the DOL entry,
//   2. every text address stored in a data section, or formed by lis + addi/ori in text, that follows a function end,
//   3. the first instruction after a function end (blr / b / bctr / rfi, then zero padding) that no branch of the
//      function before it reaches. Conditional branches and b inside the running function extend it.
//   4. with --canonical <project>: counterparts of that project's Ghidra functions whose masked bytes occur equally often in both
//      DOLs (release-port.mjs masks): adds the starts steps 1-3 miss and drops step 3's starts inside a counterpart.
// Check of the method: node tools/find-functions.mjs --project opga --check   (against its Ghidra list)
// usage: node tools/find-functions.mjs --project opga-<release> [--canonical opga] [--check]
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const argv = process.argv.slice(2), opt = k => { const i = argv.indexOf(k); return i >= 0 ? argv[i + 1] : undefined; };
const id = opt('--project'), canonical = opt('--canonical'), check = argv.includes('--check');
if (!id) { console.error('usage: node tools/find-functions.mjs --project <id> [--canonical opga] [--check]'); process.exit(2); }
const hx = v => (v >>> 0).toString(16).padStart(8, '0');

function load(project) {
  const yml = fs.readFileSync(path.join(root, 'projects', project, 'recomp.yml'), 'utf8');
  const b = fs.readFileSync(path.join(root, yml.match(/^\s+path:\s*(\S+main\.dol)\s*$/m)[1])), secs = [];
  for (let i = 0; i < 18; i++) { const o = b.readUInt32BE(i * 4), a = b.readUInt32BE(0x48 + i * 4), n = b.readUInt32BE(0x90 + i * 4); if (n) secs.push({ text: i < 7, a, end: a + n, w: Uint32Array.from({ length: n >> 2 }, (_, k) => b.readUInt32BE(o + k * 4)) }); }
  return { secs, text: secs.filter(s => s.text), entry: b.readUInt32BE(0xe0) };
}
const sext = (v, n) => (v << (32 - n)) >> (32 - n);
const inText = (d, a) => !(a & 3) && d.text.some(s => a >= s.a && a < s.end);
const word = (d, a) => { const s = d.secs.find(q => a >= q.a && a < q.end); return s ? s.w[(a - s.a) >> 2] : 0; };
const isEnd = w => w === 0x4e800020 || w === 0x4e800420 || w === 0x4c000064 || (w >>> 26 === 18 && !(w & 1));
const afterEnd = (d, a) => { let p = a - 4; while (inText(d, p) && word(d, p) === 0) p -= 4; return !inText(d, p) || isEnd(word(d, p)); };

function discover(d) {
  const starts = new Set([d.entry]);
  for (const s of d.text) s.w.forEach((w, i) => { if (w >>> 26 === 18 && (w & 3) === 1) { const t = (s.a + i * 4 + sext(w & 0x3fffffc, 26)) >>> 0; if (inText(d, t) && word(d, t)) starts.add(t); } });
  const called = new Set(starts);
  const refs = new Set();
  for (const s of d.secs) if (!s.text) for (const w of s.w) if (inText(d, w)) refs.add(w);
  for (const s of d.text) {
    const hi = new Map();
    s.w.forEach((w, i) => {
      const op = w >>> 26, rd = (w >>> 21) & 31, ra = (w >>> 16) & 31;
      if (op === 15 && ra === 0) hi.set(rd, { v: (w & 0xffff) << 16, i });
      else if (op === 14 && hi.has(ra) && i - hi.get(ra).i < 40) { const t = (hi.get(ra).v + sext(w & 0xffff, 16)) >>> 0; if (inText(d, t)) refs.add(t); }
    });
  }
  // Jump-table targets are data words too: only those after a function end count, and step 3's reach drops the rest.
  const cand = new Set([...refs].filter(t => word(d, t) && afterEnd(d, t)));
  for (const s of d.text) {
    let reach = 0, start = true;
    for (let i = 0; i < s.w.length; i++) {
      const a = s.a + i * 4, w = s.w[i], op = w >>> 26;
      if (starts.has(a)) reach = 0;
      else if (start && w !== 0 && a > reach) { starts.add(a); reach = 0; }
      if (w !== 0) start = false;
      if (op === 16 && !(w & 1)) reach = Math.max(reach, a + sext(w & 0xfffc, 16));
      if (op === 18 && !(w & 3)) { const t = a + sext(w & 0x3fffffc, 26); if (t > a && t - a < 0x4000) { let cross = false; for (let q = a + 4; q <= t; q += 4) if (starts.has(q)) { cross = true; break; } if (!cross) reach = Math.max(reach, t); } }
      if (w === 0x4e800420) for (const t of refs) if (t > a && t - a < 0x2000 && !cand.has(t)) reach = Math.max(reach, t);  // a jump table's cases
      if (isEnd(w)) start = true;
    }
  }
  return { starts, called };
}

const readList = p => new Map(fs.readFileSync(path.join(root, 'projects', p, 'ghidra_functions.txt'), 'utf8').split(/\r?\n/).filter(Boolean).map(l => { const [a, ...n] = l.split(/\s+/); return [parseInt(a, 16), n.join(' ')]; }));
const mask = w => { const op = w >>> 26; if (op === 18) return w & 0xfc000003; if (op === 15) return w & 0xffff0000; const ra = (w >>> 16) & 31; if ((op === 14 || op === 24 || (op >= 32 && op < 56)) && ra !== 1) return w & 0xffff0000; return w; };

const d = load(id), { starts, called } = discover(d);
if (canonical) {
  const c = load(canonical), list = [...readList(canonical).keys()].filter(a => inText(c, a)).sort((x, y) => x - y);
  // Slide every canonical function of 6+ instructions over the text by hash of its first 6 masked words, then compare whole.
  const index = new Map();
  const head = (dd, a) => { let k = ''; for (let i = 0; i < 6; i++) k += mask(word(dd, a + i * 4)) + ','; return k; };
  for (const s of d.text) for (let a = s.a; a + 24 <= s.end; a += 4) { const k = head(d, a); const l = index.get(k); if (l) l.push(a); else index.set(k, [a]); }
  let added = 0, dropped = 0;
  // Identical functions (twins) pair in address order when both DOLs have as many.
  const twins = new Map(), size = i => { const a = list[i], s = c.text.find(q => a >= q.a && a < q.end); return (Math.min(list[i + 1] ?? s.end, s.end) - a) >> 2; };
  const body = (dd, a, n) => { let k = ''; for (let i = 0; i < n; i++) k += mask(word(dd, a + i * 4)) + ','; return k; };
  list.forEach((a, i) => { const k = body(c, a, size(i)); const l = twins.get(k); if (l) l.push(a); else twins.set(k, [a]); });
  list.forEach((a, i) => {
    const s = c.text.find(q => a >= q.a && a < q.end), end = Math.min(list[i + 1] ?? s.end, s.end), n = (end - a) >> 2;
    if (n < 6) return;
    const hits = (index.get(head(c, a)) ?? []).filter(h => { for (let k = 6; k < n; k++) if (mask(word(c, a + k * 4)) !== mask(word(d, h + k * 4))) return false; return true; });
    const same = twins.get(body(c, a, n));
    if (!hits.length || hits.length !== same.length) return;
    const hit = hits[same.indexOf(a)];
    if (!starts.has(hit)) { starts.add(hit); added++; }
    // A start of step 3 inside the counterpart of one canonical function is a branch target the reach missed.
    for (let k = 1; k < n; k++) { const x = hit + k * 4; if (starts.has(x) && !called.has(x)) { starts.delete(x); dropped++; } }
  });
  console.log(`canonical counterparts added: ${added}, starts inside a counterpart dropped: ${dropped}`);
}
const out = [...starts].filter(a => inText(d, a)).sort((a, b) => a - b);
if (check) {
  const ref = readList(id), r = [...ref.keys()].filter(a => inText(d, a));
  const missing = r.filter(a => !starts.has(a)), extra = out.filter(a => !ref.has(a));
  console.log(`${id}: found ${out.length}, Ghidra ${r.length}, missing ${missing.length}, extra ${extra.length}`);
  console.log('missing', missing.slice(0, 40).map(hx).join(' ')); console.log('extra', extra.slice(0, 40).map(hx).join(' '));
} else {
  fs.writeFileSync(path.join(root, 'projects', id, 'ghidra_functions.txt'), out.map(a => `${hx(a)} FUN_${hx(a)}\n`).join(''));
  console.log(`projects/${id}/ghidra_functions.txt: ${out.length} functions`);
}
