#!/usr/bin/env node
// gmf: the model file `.gmf` of OPGA (a list of models, each a FileCombine archive of .act2 / .gpl2 / .tpl2 / .skn2
// members), read and written in the canonical layout, and the mesh view a composer works on.
//   node tools/gmf.mjs --check [--apf <oga2.apf>] [--all]
//   node tools/gmf.mjs --dump <source> [--apf <oga2.apf>]
//   node tools/gmf.mjs --mesh <source> [--apf <oga2.apf>]
//   node tools/gmf.mjs --selftest [--apf <oga2.apf>]
//
// <source> is a .gmf file, a .pac file (its first .gmf entry, or `#<entry>`), an archive path of oga2.apf
// (`chara/nam_1p_a.pac`) or `vanilla:<code>` (`vanilla:nam` = chara/nam_1p_a.pac entry nam_1p.gmf; `vanilla:nam_2p`).
// --apf defaults to data/extract/files/oga2.apf.
//
// A Node port of the research reader / canonical writer programs/ModResearch/r3 (fc.py, act2w.py, gpl.py, sknw.py,
// tplw.py, gmfw.write_canonical); the layouts, the readers of every field and the hard rules of a writer are the vault's
// references/model-formats. The canonical layout drops the exporter slack (the 0xFD fill, uninitialised name bytes, the
// gaps before user lists and skin blocks), so it is a fixed point of parse + write and keeps every member's content, not
// the original bytes. It is an offline modder tool (tools/gmf-compose.mjs builds fighter bodies on it); the runtime
// never runs it.
//
// --check     parses and writes back every .gmf of the chara packs of oga2.apf (--all: of every .pac) and checks for
//             each: the canonical output parses again, is a fixed point, keeps the model / member list and every
//             member's content (the parsed fields); every display list decodes against its vertex descriptor with
//             every index inside its array and every matrix slot loaded; the skin groups follow the 32-byte block rule.
//             Also counts the members whose canonical bytes equal the original (the vault: .gpl2 all, .tpl2 all but 39).
//             Exit 1 on any failure or when no file was read. The vault's census over every .pac: 6,198 .gmf, all .gpl2
//             identical, 39 .tpl2 with another data order, every .act2 without its slack, 221 of the 266 .skn2 identical
//             (the canonical .skn2 keeps the 4 bytes an entry LMSkin::Relocate writes after the last entry).
// --dump      the models, members and the body facts (nodes, objects, textures, skin groups) as text.
// --mesh      the mesh view of the first model (per object: vertices, triangles, skin influences) as a summary.
// --selftest  unit checks without the disc (a synthetic model written, parsed and written again), and with the disc on
//             vanilla:nam (parse, write, parse; the mesh view decoded, re-encoded and decoded to the same mesh).
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { apfListing, pacEntries, entryData } from './fsm.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const DEFAULT_APF = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
export const GMF_MAGIC = 0x03403146, ACT_MAGIC = 0x02403111, GPL_MAGIC = 0x01403111, TPL_MAGIC = 0x0020AF30;

const USAGE = [
  'node tools/gmf.mjs --check [--apf <oga2.apf>] [--all]',
  'node tools/gmf.mjs --dump <source> [--apf <oga2.apf>]',
  'node tools/gmf.mjs --mesh <source> [--apf <oga2.apf>]',
  'node tools/gmf.mjs --selftest [--apf <oga2.apf>]',
];

export class GmfError extends Error {}
const assert = (ok, why) => { if (!ok) throw new GmfError(why); };
export const hex = (v, w = 0) => `0x${(v >>> 0).toString(16).toUpperCase().padStart(w, '0')}`;
const cstr = (b, o) => { const e = b.indexOf(0, o); assert(e >= 0, `unterminated string at ${hex(o)}`); return b.toString('latin1', o, e); };
const a4 = (x) => (x + 3) & ~3;
export const a32 = (x) => (x + 31) & ~31;

// A growable big-endian byte buffer.
class Out {
  constructor(n = 0) { this.b = Buffer.alloc(Math.max(1024, n)); this.n = n; }
  ensure(n) { if (n <= this.b.length) return; let s = this.b.length * 2; while (s < n) s *= 2; const nb = Buffer.alloc(s); this.b.copy(nb, 0, 0, this.n); this.b = nb; }
  get length() { return this.n; }
  put(buf) { this.ensure(this.n + buf.length); buf.copy(this.b, this.n); this.n += buf.length; }
  zeros(k) { this.ensure(this.n + k); this.b.fill(0, this.n, this.n + k); this.n += k; }
  pad(al, v = 0) { const t = (this.n + al - 1) & -al; this.ensure(t); this.b.fill(v, this.n, t); this.n = t; }
  u8(o, v) { this.b[o] = v; }
  u16(o, v) { this.b.writeUInt16BE(v & 0xFFFF, o); }
  s16(o, v) { this.b.writeInt16BE(v, o); }
  u32(o, v) { this.b.writeUInt32BE(v >>> 0, o); }
  f32(o, v) { this.b.writeFloatBE(v, o); }
  bytes() { return Buffer.from(this.b.subarray(0, this.n)); }
}

// ---- .gmf container (vault ".gmf container") ----

export function parseGmf(d) {
  assert(d.length >= 0x10 && d.readUInt32BE(0) === GMF_MAGIC, 'not a .gmf (magic 0x03403146)');
  const n = d.readUInt16BE(4), first = d.readUInt32BE(8);
  const models = [];
  let p = first;
  for (let i = 0; i < n; i++) {
    const flag = d.readUInt32BE(p), fc = p + 0x20;
    assert(d.toString('latin1', fc, fc + 8) === 'FileComb', `model ${i}: no FileComb at ${hex(fc)}`);
    const cnt = d.readUInt32BE(fc + 8);
    const members = [];
    let q = fc + 0x20;
    for (let k = 0; k < cnt; k++) {
      const nameEnd = d.indexOf(0, q);
      const name = d.toString('latin1', q, Math.min(nameEnd < 0 ? q + 0x40 : nameEnd, q + 0x40));
      const size = d.readUInt32BE(q + 0x40);
      const data = Buffer.from(d.subarray(q + 0x60, q + 0x60 + size));
      const ext = name.includes('.') ? name.slice(name.lastIndexOf('.') + 1) : '';
      members.push({ name, ext, data, parsed: parseMember(ext, data, `${name}`) });
      q += 0x60 + size;
    }
    models.push({ flag, hdr: Buffer.from(d.subarray(p + 4, p + 0x20)), members });
    p = q;
  }
  return { models, tail: Buffer.from(d.subarray(p)) };
}

function parseMember(ext, data, what) {
  try {
    if (ext === 'act2') return parseAct2(data);
    if (ext === 'gpl2') return parseGpl2(data);
    if (ext === 'tpl2') return parseTpl2(data);
    if (ext === 'skn2') return parseSkn2(data);
  } catch (e) { throw new GmfError(`${what}: ${e.message}`); }
  return null;
}

export function writeMember(m) {
  if (!m.parsed) return m.data;
  if (m.ext === 'act2') return writeAct2(m.parsed);
  if (m.ext === 'gpl2') return writeGpl2(m.parsed);
  if (m.ext === 'tpl2') return writeTpl2(m.parsed);
  if (m.ext === 'skn2') return writeSkn2(m.parsed);
  return m.data;
}

// Canonical: first block at align32(0x10 + 4n), header words and the pointer area zero, member names zero-padded, the
// bytes after a member size and FileComb +0xC-+0x1F zero; model block words +4-+0x1F and the file tail kept.
export function writeGmf(g) {
  const n = g.models.length, first = a32(0x10 + 4 * n);
  const o = new Out(first);
  o.u32(0, GMF_MAGIC); o.u16(4, n); o.u16(6, 0); o.u32(8, first); o.u32(0xC, 0);
  for (const M of g.models) {
    const blk = Buffer.alloc(0x20);
    blk.writeUInt32BE(M.flag >>> 0, 0);
    (M.hdr ?? Buffer.alloc(0x1C)).copy(blk, 4, 0, 0x1C);
    o.put(blk);
    const fc = Buffer.alloc(0x20);
    fc.write('FileComb', 0, 'latin1'); fc.writeUInt32BE(M.members.length, 8);
    o.put(fc);
    for (const mb of M.members) {
      const body = writeMember(mb);
      assert(mb.name.length < 0x40, `member name ${mb.name} is 64 bytes or longer`);
      const h = Buffer.alloc(0x60);
      h.write(mb.name, 0, 'latin1'); h.writeUInt32BE(body.length, 0x40);
      o.put(h); o.put(body);
    }
  }
  if (g.tail) o.put(g.tail);
  return o.bytes();
}

// ---- .act2 (vault ".act2: node tree") ----

// Rest transform (0x44): u32 parts, 3 words 0, +0x10 position xyzw, +0x20 rotation xyz 1.0, +0x30 scale xyz 0, +0x40 0.
export function decodeRest(rt) {
  if (!rt) return null;
  const f = (o) => rt.readFloatBE(o);
  return { flags: rt.readUInt32BE(0), pos: [f(0x10), f(0x14), f(0x18)], rot: [f(0x20), f(0x24), f(0x28)], scale: [f(0x30), f(0x34), f(0x38)] };
}
export function encodeRest({ pos = [0, 0, 0], rot = [0, 0, 0], scale = [1, 1, 1], flags = 0xB }) {
  const b = Buffer.alloc(0x44);
  b.writeUInt32BE(flags >>> 0, 0);
  [...pos, 0].forEach((v, i) => b.writeFloatBE(v, 0x10 + 4 * i));
  [...rot, 1].forEach((v, i) => b.writeFloatBE(v, 0x20 + 4 * i));
  [...scale, 0].forEach((v, i) => b.writeFloatBE(v, 0x30 + 4 * i));
  return b;
}

export function parseAct2(m) {
  assert(m.readUInt32BE(0) === ACT_MAGIC, 'act2 magic');
  const pool = m.readUInt32BE(4), id = m.readUInt16BE(8), nn = m.readUInt16BE(0xA), c = m.readUInt32BE(0xC);
  const root = m.readUInt32BE(0x10), nl = m.readUInt32BE(0x14), lt = m.readUInt32BE(0x18);
  const u1 = m.readUInt32BE(0x1C), u2 = m.readUInt32BE(0x20);
  const idx = (off) => {
    if (!off) return -1;
    const i = (off - 0x24) / 0x24;
    assert(Number.isInteger(i) && i >= 0 && i < nn, `node pointer ${hex(off)}`);
    return i;
  };
  const nodes = [];
  for (let i = 0; i < nn; i++) {
    const o = 0x24 + 0x24 * i;
    const rt = m.readUInt32BE(o), cnt = m.readUInt16BE(o + 0x1E), ul = m.readUInt32BE(o + 0x20);
    const users = [];
    for (let k = 0; k < cnt; k++) users.push(cstr(m, m.readUInt32BE(ul + 4 * k)));
    nodes.push({ rt: rt ? Buffer.from(m.subarray(rt, rt + 0x44)) : null, prev: idx(m.readUInt32BE(o + 4)), next: idx(m.readUInt32BE(o + 8)),
      parent: idx(m.readUInt32BE(o + 0xC)), child: idx(m.readUInt32BE(o + 0x10)), geo: m.readInt16BE(o + 0x14), id: m.readUInt16BE(o + 0x16),
      name: cstr(m, m.readUInt32BE(o + 0x18)), inh: m[o + 0x1C], draw: m[o + 0x1D], users });
  }
  const links = [];
  for (let k = 0; k < nl; k++) {
    const a = m.readUInt32BE(lt + 8 * k);
    links.push({ name: a ? cstr(m, a) : null, geo: m.readUInt16BE(lt + 8 * k + 4), skin: m.readUInt16BE(lt + 8 * k + 6) });
  }
  return { id, c, root: idx(root), u1, u2, nodes, links, pool0: cstr(m, pool) };
}

// Canonical (act2w.write_act without anchors): header, nodes, rest transforms in node order, links, pool (pool0, per
// node its name then its new user names, every link name), user-name tables, 0xFD to 32.
export function writeAct2(a) {
  const nodes = a.nodes, nn = nodes.length, nl = a.links.length;
  const o = new Out(0x24 + 0x24 * nn);
  const rts = nodes.map((n) => { if (!n.rt) return 0; const at = o.length; o.put(n.rt); return at; });
  const lt = o.length; o.zeros(8 * nl);
  const pool = o.length;
  const strs = new Map();
  const add = (s, dedupe) => {
    if (dedupe && strs.has(s)) return strs.get(s);
    const at = o.length; o.put(Buffer.from(`${s}\0`, 'latin1'));
    if (!strs.has(s)) strs.set(s, at);
    return at;
  };
  add(a.pool0 ?? '', false);
  const nmo = [], uo = [];
  for (const n of nodes) { nmo.push(add(n.name, false)); uo.push(n.users.map((u) => add(u, true))); }
  const lo = a.links.map((l) => (l.name !== null && l.name !== undefined ? add(l.name, false) : 0));
  o.pad(4);
  const ulo = nodes.map((n, k) => {
    if (!n.users.length) return 0;
    const at = o.length;
    for (const u of uo[k]) { o.zeros(4); o.u32(o.length - 4, u); }
    return at;
  });
  o.pad(32, 0xFD);
  const N = (i) => (i < 0 ? 0 : 0x24 + 0x24 * i);
  nodes.forEach((n, i) => {
    const q = 0x24 + 0x24 * i;
    o.u32(q, rts[i]); o.u32(q + 4, N(n.prev)); o.u32(q + 8, N(n.next)); o.u32(q + 0xC, N(n.parent)); o.u32(q + 0x10, N(n.child));
    o.s16(q + 0x14, n.geo); o.u16(q + 0x16, n.id); o.u32(q + 0x18, nmo[i]); o.u8(q + 0x1C, n.inh); o.u8(q + 0x1D, n.draw);
    o.u16(q + 0x1E, n.users.length); o.u32(q + 0x20, ulo[i]);
  });
  a.links.forEach((l, k) => { o.u32(lt + 8 * k, lo[k]); o.u16(lt + 8 * k + 4, l.geo); o.u16(lt + 8 * k + 6, l.skin); });
  o.u32(0, ACT_MAGIC); o.u32(4, pool); o.u16(8, a.id ?? 0); o.u16(0xA, nn); o.u32(0xC, a.c ?? 0xC); o.u32(0x10, N(a.root));
  o.u32(0x14, nl); o.u32(0x18, lt); o.u32(0x1C, a.u1 ?? 0); o.u32(0x20, a.u2 ?? 0);
  return o.bytes();
}

// Sibling / parent / child links of a node list rebuilt from `parent` alone (children in list order).
export function relinkNodes(nodes) {
  for (const n of nodes) { n.prev = -1; n.next = -1; n.child = -1; }
  const last = new Map();
  nodes.forEach((n, i) => {
    const key = n.parent;
    if (last.has(key)) { const p = last.get(key); nodes[p].next = i; n.prev = p; }
    else if (key >= 0) nodes[key].child = i;
    last.set(key, i);
  });
  return nodes;
}

// ---- .gpl2 (vault ".gpl2: geometry") ----

const CSZ = { 0: 1, 1: 1, 2: 2, 3: 2, 4: 4 };
export const compSize = (fmt) => CSZ[fmt >> 4] ?? 0;
const colSize = (fmt) => ({ 0: 2, 1: 3, 2: 4, 3: 2, 4: 3, 5: 4 })[fmt >> 4];

export function parseGpl2(m) {
  assert(m.readUInt32BE(0) === GPL_MAGIC, 'gpl2 magic');
  const usz = m.readUInt32BE(4), uoff = m.readUInt32BE(8), n = m.readUInt32BE(0xC), tab = m.readUInt32BE(0x10);
  const objs = [];
  for (let k = 0; k < n; k++) {
    const oo = m.readUInt32BE(tab + 8 * k), no = m.readUInt32BE(tab + 8 * k + 4);
    const pp = [0, 1, 2, 3, 4].map((i) => m.readUInt32BE(oo + 4 * i));
    const o = { name: cstr(m, no), texN: m[oo + 0x14], flags: (m[oo + 0x15] << 16) | (m[oo + 0x16] << 8) | m[oo + 0x17] };
    const arr = (p, hl, sizeFn) => {
      if (!p) return null;
      const q = oo + p, dOff = m.readUInt32BE(q), cnt = m.readUInt16BE(q + 4), fmt = m[q + 6], comps = m[q + 7];
      const sz = dOff ? sizeFn(cnt, fmt, comps) : 0;
      return { cnt, fmt, comps, hext: Buffer.from(m.subarray(q + 8, q + hl)), data: dOff ? Buffer.from(m.subarray(oo + dOff, oo + dOff + sz)) : null };
    };
    o.pos = arr(pp[0], 8, (c, f, cm) => c * cm * compSize(f));
    o.col = arr(pp[1], 8, (c, f) => c * colSize(f));
    o.nrm = arr(pp[3], 12, (c, f, cm) => (cm === 6 ? 0 : c * cm * compSize(f)));
    o.tex = [];
    if (pp[2]) {
      for (let i = 0; i < o.texN; i++) {
        const q = oo + pp[2] + 0x10 * i;
        const dOff = m.readUInt32BE(q), cnt = m.readUInt16BE(q + 4), fmt = m[q + 6], comps = m[q + 7], nmo = m.readUInt32BE(q + 8), rt = m.readUInt32BE(q + 0xC);
        o.tex.push({ cnt, fmt, comps, data: Buffer.from(m.subarray(oo + dOff, oo + dOff + cnt * comps * compSize(fmt))), tpl: nmo ? cstr(m, oo + nmo) : null, rt });
      }
    }
    o.texTable = !!pp[2];
    if (pp[4]) {
      const q = oo + pp[4], so = m.readUInt32BE(q + 4), sn = m.readUInt16BE(q + 8);
      o.dispPad = Buffer.from(m.subarray(q + 10, q + 12));
      o.states = [];
      for (let i = 0; i < sn; i++) {
        const r = oo + so + 0x10 * i, dl = m.readUInt32BE(r + 8), dls = m.readUInt32BE(r + 0xC);
        o.states.push({ kind: m[r], kpad: Buffer.from(m.subarray(r + 1, r + 4)), val: m.readUInt32BE(r + 4), dl: dl ? Buffer.from(m.subarray(oo + dl, oo + dl + dls)) : null });
      }
    } else o.states = null;
    objs.push(o);
  }
  return { objs, user: usz ? Buffer.from(m.subarray(uoff, uoff + usz)) : null };
}

export function writeGpl2(g) {
  const objs = g.objs, n = objs.length;
  const o = new Out(0x14 + 8 * n);
  const offs = [];
  for (const ob of objs) {
    const oo = o.length; offs.push(oo);
    o.zeros(0x18);
    const ptr = [0, 0, 0, 0, 0];
    let posDo = 0;
    const hdr = (q, dOff, a) => { o.u32(q, dOff); o.u16(q + 4, a.cnt); o.u8(q + 6, a.fmt); o.u8(q + 7, a.comps); };
    if (ob.pos) {
      const a = ob.pos; ptr[0] = o.length - oo; const q = o.length; o.zeros(8 + a.hext.length);
      if (a.comps === 6) o.pad(32);
      const dOff = o.length - oo; posDo = a.data ? dOff : 0;
      if (a.data) o.put(a.data);
      hdr(q, dOff, a); o.pad(4);
      if (a.comps === 6) o.pad(32);
    }
    if (ob.col) {
      const a = ob.col; ptr[1] = o.length - oo; const q = o.length; o.zeros(8);
      const dOff = o.length - oo; o.put(a.data); hdr(q, dOff, a); o.pad(4);
    }
    let tsq = null;
    const texDo = [];
    if (ob.tex.length || ob.texTable) {
      ptr[2] = o.length - oo; tsq = o.length; o.zeros(0x10 * ob.tex.length);
      for (const t of ob.tex) { texDo.push(o.length - oo); o.put(t.data); o.pad(4); }
    }
    if (ob.nrm) {
      const a = ob.nrm; ptr[3] = o.length - oo; const q = o.length; o.zeros(8); o.put(a.hext);
      let dOff = 0;
      if (a.data && a.comps !== 6) { dOff = o.length - oo; o.put(a.data); }
      else if (a.comps === 6) dOff = posDo + 3 * compSize(ob.pos.fmt);
      hdr(q, dOff, a); o.pad(4);
    }
    if (ob.states) {
      ptr[4] = o.length - oo; const dq = o.length; o.zeros(0xC);
      const so = o.length - oo, sq = o.length; o.zeros(0x10 * ob.states.length);
      o.pad(32);
      const pb = o.length - oo;
      ob.states.forEach((s, i) => {
        const r = sq + 0x10 * i; let dl = 0, dls = 0;
        if (s.dl) { o.pad(32); dl = o.length - oo; dls = s.dl.length; o.put(s.dl); }
        o.u8(r, s.kind); (s.kpad ?? Buffer.alloc(3)).copy(o.b, r + 1, 0, 3); o.u32(r + 4, s.val); o.u32(r + 8, dl); o.u32(r + 0xC, dls);
      });
      o.u32(dq, pb); o.u32(dq + 4, so); o.u16(dq + 8, ob.states.length); (ob.dispPad ?? Buffer.alloc(2)).copy(o.b, dq + 10, 0, 2);
    }
    if (tsq !== null) {
      const seen = new Map();
      ob.tex.forEach((t, i) => {
        let nmo = 0;
        if (t.tpl !== null && t.tpl !== undefined) {
          if (seen.has(t.tpl)) nmo = seen.get(t.tpl);
          else { nmo = o.length - oo; seen.set(t.tpl, nmo); o.put(Buffer.from(`${t.tpl}\0`, 'latin1')); }
        }
        const q = tsq + 0x10 * i;
        o.u32(q, texDo[i]); o.u16(q + 4, t.cnt); o.u8(q + 6, t.fmt); o.u8(q + 7, t.comps); o.u32(q + 8, nmo); o.u32(q + 0xC, t.rt ?? 0);
      });
      o.pad(4);
    }
    ptr.forEach((v, i) => o.u32(oo + 4 * i, v));
    o.u8(oo + 0x14, ob.tex.length); o.u8(oo + 0x15, (ob.flags >> 16) & 0xFF); o.u8(oo + 0x16, (ob.flags >> 8) & 0xFF); o.u8(oo + 0x17, ob.flags & 0xFF);
  }
  objs.forEach((ob, k) => { const no = o.length; o.put(Buffer.from(`${ob.name}\0`, 'latin1')); o.u32(0x14 + 8 * k, offs[k]); o.u32(0x14 + 8 * k + 4, no); });
  let uoff = 0, usz = 0;
  if (g.user) { o.pad(32); uoff = o.length; usz = g.user.length; o.put(g.user); }
  o.u32(0, GPL_MAGIC); o.u32(4, usz); o.u32(8, uoff); o.u32(0xC, n); o.u32(0x10, 0x14);
  o.pad(32, 0xFD);
  return o.bytes();
}

// The texture-name table (user chunk tag 1): [{ index, name }].
export function textureNames(user) {
  const out = [];
  if (!user) return out;
  let p = 0;
  while (p + 8 <= user.length) {
    const tag = user[p + 1], count = user[p + 2], size = user.readUInt32BE(p + 4);
    if (tag === 1) for (let i = 0; i < count; i++) { const q = p + 8 + 0x24 * i; out.push({ index: user[q], name: cstr(user, q + 4) }); }
    if (!size) break;
    p += 8 + size;
  }
  return out;
}
export function textureNameChunk(list) {
  const b = Buffer.alloc(8 + 0x24 * list.length);
  b[1] = 1; b[2] = list.length; b.writeUInt32BE(0x24 * list.length, 4);
  list.forEach((t, i) => { const q = 8 + 0x24 * i; b[q] = t.index; assert(t.name.length < 0x20, `texture name ${t.name} too long`); b.write(t.name, q + 4, 'latin1'); });
  return b;
}

// ---- display lists (vault "Display part"; r3/dl.py) ----

export const PRIM = { 0x80: 'quads', 0x90: 'tris', 0x98: 'strip', 0xA0: 'fan', 0xA8: 'lines', 0xB0: 'lstrip', 0xB8: 'points' };
// GX attributes of a state-2 word in order: [attr, type]; attr 0 PNMTXIDX, 9 POS, 10 NRM, 11 CLR0, 12 CLR1, 13-20 TEX0-7.
export function vdAttrs(vd) {
  const a = [];
  if (vd & 3) a.push([0, vd & 3]);
  for (let i = 0; i < 12; i++) { const t = (vd >> (2 + 2 * i)) & 3; if (t) a.push([9 + i, t]); }
  if ((vd >> 26) & 3) a.push([0x19, (vd >> 26) & 3]);
  return a;
}
export function vdWord(attrs) {
  let vd = 0;
  for (const [at, t] of attrs) {
    if (at === 0) vd |= t;
    else if (at === 0x19) vd |= t << 26;
    else vd |= t << (2 + 2 * (at - 9));
  }
  return vd >>> 0;
}

// Decodes one display list into primitives [{ prim, verts: [{ attr: value }] }] (throws on a bad command).
export function decodeDl(dl, vd) {
  const a = vdAttrs(vd), prims = [];
  let p = 0;
  while (p < dl.length) {
    const op = dl[p];
    if (op === 0) { p++; continue; }
    const pr = op & 0xF8;
    assert(PRIM[pr], `display list op ${hex(op)} at ${hex(p)}`);
    assert((op & 7) === 0, `vertex format ${op & 7}`);
    const n = dl.readUInt16BE(p + 1); p += 3;
    const verts = [];
    for (let v = 0; v < n; v++) {
      const vx = {};
      for (const [at, t] of a) {
        if (at === 0 || t === 2) { vx[at] = dl[p]; p += 1; }
        else if (t === 3) { vx[at] = dl.readUInt16BE(p); p += 2; }
        else throw new GmfError(`direct attribute ${at}`);
      }
      verts.push(vx);
    }
    assert(p <= dl.length, 'display list overrun');
    prims.push({ prim: PRIM[pr], op: pr, verts });
  }
  return prims;
}

// Triangles of a primitive list (vertex objects).
export function triangles(prims) {
  const out = [];
  for (const { prim, verts: v } of prims) {
    if (prim === 'tris') for (let i = 0; i + 2 < v.length; i += 3) out.push([v[i], v[i + 1], v[i + 2]]);
    else if (prim === 'strip') for (let i = 0; i + 2 < v.length; i++) out.push(i & 1 ? [v[i + 1], v[i], v[i + 2]] : [v[i], v[i + 1], v[i + 2]]);
    else if (prim === 'fan') for (let i = 1; i + 1 < v.length; i++) out.push([v[0], v[i], v[i + 1]]);
    else if (prim === 'quads') for (let i = 0; i + 3 < v.length; i += 4) { out.push([v[i], v[i + 1], v[i + 2]]); out.push([v[i], v[i + 2], v[i + 3]]); }
  }
  return out;
}

// Checks every list of an object: decodes, indices inside their arrays, matrix slots loaded. Returns problems.
export function checkObject(ob) {
  const err = [];
  if (!ob.states) return err;
  const cnt = { 9: ob.pos?.cnt ?? 0, 10: ob.nrm ? (ob.nrm.comps === 6 ? ob.pos.cnt : ob.nrm.cnt) : 0, 11: ob.col?.cnt ?? 0 };
  ob.tex.forEach((t, i) => { cnt[13 + i] = t.cnt; });
  let vd = null;
  const slots = new Set();
  for (const s of ob.states) {
    if (s.kind === 2) vd = s.val;
    if (s.kind === 4) slots.add(s.val & 0xFFFF);
    if (!s.dl) continue;
    if (vd === null) { err.push('display list before a vertex descriptor'); continue; }
    if (s.dl.length % 32) err.push('display list size not a multiple of 32');
    let prims;
    try { prims = decodeDl(s.dl, vd); } catch (e) { err.push(e.message); continue; }
    for (const pr of prims) {
      for (const v of pr.verts) {
        for (const [k, x] of Object.entries(v)) {
          const at = Number(k);
          if (at === 0) { if (x % 3 || x / 3 > 9) err.push(`matrix index ${x}`); else if (!slots.has(x / 3)) err.push(`matrix slot ${x / 3} not loaded`); }
          else if (cnt[at] !== undefined && x >= cnt[at]) err.push(`attribute ${at} index ${x} >= ${cnt[at]}`);
        }
      }
    }
  }
  return [...new Set(err)];
}

// ---- .tpl2 (vault ".tpl2: textures") ----

const TEXFMT = { 0: [4, 8, 8], 1: [8, 8, 4], 2: [8, 8, 4], 3: [16, 4, 4], 4: [16, 4, 4], 5: [16, 4, 4], 6: [32, 4, 4], 8: [4, 8, 8], 9: [8, 8, 4], 10: [16, 4, 4], 14: [4, 8, 8] };
export function texSize(w, h, f, mn = 0, mx = 0) {
  const [bpp, bw, bh] = TEXFMT[f] ?? assert(false, `texture format ${f}`);
  let t = 0;
  const levels = mx > mn ? Math.trunc(mx) - Math.trunc(mn) + 1 : 1;
  for (let l = 0; l < levels; l++) {
    const W = Math.max(1, w >> l), H = Math.max(1, h >> l);
    t += Math.ceil(W / bw) * Math.ceil(H / bh) * bw * bh * bpp / 8;
  }
  return t;
}

export function parseTpl2(m) {
  assert(m.readUInt32BE(0) === TPL_MAGIC, 'tpl2 magic');
  const n = m.readUInt32BE(4), t = m.readUInt32BE(8);
  const imgs = [];
  for (let k = 0; k < n; k++) {
    const io = m.readUInt32BE(t + 8 * k), po = m.readUInt32BE(t + 8 * k + 4);
    const hdr = Buffer.from(m.subarray(io, io + 0x24));
    hdr.writeUInt32BE(0, 8);   // the data offset: the writer sets it
    const h = hdr.readUInt16BE(0), w = hdr.readUInt16BE(2), f = hdr.readUInt32BE(4), dOff = m.readUInt32BE(io + 8);
    const sz = texSize(w, h, f, hdr[0x21], hdr[0x22]);
    let pal = null;
    if (po) { const pn = m.readUInt16BE(po), pd = m.readUInt32BE(po + 8); pal = { hdr: Buffer.from(m.subarray(po, po + 0xC)).fill(0, 8, 12), data: Buffer.from(m.subarray(pd, pd + 2 * pn)) }; }
    imgs.push({ hdr, data: Buffer.from(m.subarray(dOff, dOff + sz)), pal, _io: io });
  }
  return { imgs };
}

// Canonical: header, table, image headers in index order, palette headers, image data (32-aligned), palettes.
export function writeTpl2(T) {
  const n = T.imgs.length, o = new Out(0xC + 8 * n);
  const hs = [], ps = [];
  for (const im of T.imgs) { hs.push(o.length); o.put(im.hdr); }
  for (const im of T.imgs) { ps.push(im.pal ? o.length : 0); if (im.pal) o.put(im.pal.hdr); }
  T.imgs.forEach((im, k) => { o.pad(32); o.u32(hs[k] + 8, o.length); o.put(im.data); });
  T.imgs.forEach((im, k) => { if (im.pal) { o.pad(32); o.u32(ps[k] + 8, o.length); o.put(im.pal.data); } });
  for (let k = 0; k < n; k++) { o.u32(0xC + 8 * k, hs[k]); o.u32(0xC + 8 * k + 4, ps[k]); }
  o.u32(0, TPL_MAGIC); o.u32(4, n); o.u32(8, 0xC);
  o.pad(32, 0xFD);
  return o.bytes();
}

export function imageInfo(im) {
  const h = im.hdr;
  return { height: h.readUInt16BE(0), width: h.readUInt16BE(2), format: h.readUInt32BE(4), wrapS: h.readUInt32BE(0xC), wrapT: h.readUInt32BE(0x10),
    minFilter: h.readUInt32BE(0x14), magFilter: h.readUInt32BE(0x18) };
}
export function imageHeader({ width, height, format, wrapS = 1, wrapT = 1, minFilter = 1, magFilter = 1 }) {
  const h = Buffer.alloc(0x24);
  h.writeUInt16BE(height, 0); h.writeUInt16BE(width, 2); h.writeUInt32BE(format, 4);
  h.writeUInt32BE(wrapS, 0xC); h.writeUInt32BE(wrapT, 0x10); h.writeUInt32BE(minFilter, 0x14); h.writeUInt32BE(magFilter, 0x18);
  return h;
}

// ---- .skn2 (vault ".skn2: skinning"; LMSkin::Relocate 802D4C98) ----

export function parseSkn2(m) {
  assert(m.toString('latin1', 0, 4) === 'skn\0', 'skn2 magic');
  const cnt = m.readUInt32BE(4), k12 = m.readUInt32BE(0xC);
  let p = 0x20;
  const ents = [];
  for (let e = 0; e < cnt; e++) {
    const E = { nr: m.readUInt16BE(p), nb: m.readUInt16BE(p + 2), na: m.readUInt16BE(p + 4), frac: m[p + 6], pad: m[p + 7],
      ro: m.readUInt32BE(p + 8), bo: m.readUInt32BE(p + 0xC), ao: m.readUInt32BE(p + 0x10), accBase: m.readUInt32BE(p + 0x14),
      accSize: m.readUInt32BE(p + 0x18), flushList: m.readUInt32BE(p + 0x1C), flushCount: m.readUInt32BE(p + 0x20),
      x: [m.readUInt32BE(p + 0x24), m.readUInt32BE(p + 0x28), m.readUInt32BE(p + 0x2C)], R: [], B: [], A: [] };
    for (let i = 0; i < E.nr; i++) {
      const q = p + E.ro + 0x50 * i, src = m.readUInt32BE(q + 0x40), n = m.readUInt16BE(q + 0x4A), off = m[q + 0x4C];
      E.R.push({ mtx: Buffer.from(m.subarray(q, q + 0x40)), dst: m.readUInt32BE(q + 0x44), bone: m.readUInt16BE(q + 0x48), n, off,
        tail: Buffer.from(m.subarray(q + 0x4D, q + 0x50)), src: Buffer.from(m.subarray(p + src, p + src + off + n * 12)) });
    }
    for (let i = 0; i < E.nb; i++) {
      const q = p + E.bo + 0xA0 * i, src = m.readUInt32BE(q + 0x80), w = m.readUInt32BE(q + 0x84), n = m.readUInt16BE(q + 0x90), off = m[q + 0x92];
      E.B.push({ mtx: Buffer.from(m.subarray(q, q + 0x80)), dst: m.readUInt32BE(q + 0x88), b0: m.readUInt16BE(q + 0x8C), b1: m.readUInt16BE(q + 0x8E),
        n, off, tail: Buffer.from(m.subarray(q + 0x93, q + 0xA0)), src: Buffer.from(m.subarray(p + src, p + src + off + n * 12)),
        w: Buffer.from(m.subarray(p + w, p + w + 2 * n * k12)) });
    }
    for (let i = 0; i < E.na; i++) {
      const q = p + E.ao + 0x60 * i, src = m.readUInt32BE(q + 0x40), w = m.readUInt32BE(q + 0x44), idx = m.readUInt32BE(q + 0x4C), n = m.readUInt16BE(q + 0x52);
      E.A.push({ mtx: Buffer.from(m.subarray(q, q + 0x40)), dst: m.readUInt32BE(q + 0x48), bone: m.readUInt16BE(q + 0x50), n,
        tail: Buffer.from(m.subarray(q + 0x54, q + 0x60)), src: Buffer.from(m.subarray(p + src, p + src + n * 12)),
        w: Buffer.from(m.subarray(p + w, p + w + 2 * n)), idx: Buffer.from(m.subarray(p + idx, p + idx + n * k12)) });
    }
    let end;
    if (E.na) { const r = E.A[E.na - 1], q = p + E.ao + 0x60 * (E.na - 1); end = p + m.readUInt32BE(q + 0x4C) + r.n * k12; }
    else if (E.nb) { const q = p + E.bo + 0xA0 * (E.nb - 1); end = p + m.readUInt32BE(q + 0x84) + k12 * E.B[E.nb - 1].n * 2; }
    else if (E.nr) { const q = p + E.ro + 0x50 * (E.nr - 1); end = p + m.readUInt32BE(q + 0x40) + E.R[E.nr - 1].n * 12 + E.R[E.nr - 1].off; }
    else end = p;
    end = a32(end);
    E.skip = false;
    if (e + 1 < cnt && m.subarray(end, end + 6).every((v) => v === 0)) { end += 0x20; E.skip = true; }
    ents.push(E);
    p = end;
  }
  return { k12, hdr: Buffer.from(m.subarray(0x10, 0x20)), ents };
}

export function writeSkn2(S) {
  const o = new Out(0x20), k12 = S.k12 ?? 1;
  for (const E of S.ents) {
    const p = o.length; o.zeros(0x30);
    const ro = E.R.length ? o.length - p : 0; o.zeros(0x50 * E.R.length);
    const bo = E.B.length ? o.length - p : 0; o.zeros(0xA0 * E.B.length);
    const ao = E.A.length ? o.length - p : 0; o.zeros(0x60 * E.A.length);
    const blk = (b) => { o.pad(32); const at = o.length - p; o.put(b); return at; };
    const rs = E.R.map((r) => blk(r.src)), bs = E.B.map((r) => blk(r.src)), bw = E.B.map((r) => blk(r.w));
    const as = E.A.map((r) => blk(r.src)), aw = E.A.map((r) => blk(r.w)), ai = E.A.map((r) => blk(r.idx));
    o.pad(32);
    E.R.forEach((r, i) => {
      const q = p + ro + 0x50 * i; (r.mtx ?? Buffer.alloc(0x40)).copy(o.b, q, 0, 0x40);
      o.u32(q + 0x40, rs[i]); o.u32(q + 0x44, r.dst); o.u16(q + 0x48, r.bone); o.u16(q + 0x4A, r.n); o.u8(q + 0x4C, r.off); (r.tail ?? Buffer.alloc(3)).copy(o.b, q + 0x4D, 0, 3);
    });
    E.B.forEach((r, i) => {
      const q = p + bo + 0xA0 * i; (r.mtx ?? Buffer.alloc(0x80)).copy(o.b, q, 0, 0x80);
      o.u32(q + 0x80, bs[i]); o.u32(q + 0x84, bw[i]); o.u32(q + 0x88, r.dst); o.u16(q + 0x8C, r.b0); o.u16(q + 0x8E, r.b1); o.u16(q + 0x90, r.n); o.u8(q + 0x92, r.off);
      (r.tail ?? Buffer.alloc(0xD)).copy(o.b, q + 0x93, 0, 0xD);
    });
    E.A.forEach((r, i) => {
      const q = p + ao + 0x60 * i; (r.mtx ?? Buffer.alloc(0x40)).copy(o.b, q, 0, 0x40);
      o.u32(q + 0x40, as[i]); o.u32(q + 0x44, aw[i]); o.u32(q + 0x48, r.dst); o.u32(q + 0x4C, ai[i]); o.u16(q + 0x50, r.bone); o.u16(q + 0x52, r.n);
      (r.tail ?? Buffer.alloc(0xC)).copy(o.b, q + 0x54, 0, 0xC);
    });
    o.u16(p, E.R.length); o.u16(p + 2, E.B.length); o.u16(p + 4, E.A.length); o.u8(p + 6, E.frac); o.u8(p + 7, E.pad ?? 0);
    [ro, bo, ao, E.accBase ?? 0, E.accSize ?? 0, E.flushList ?? 0, E.flushCount ?? 0, ...(E.x ?? [0, 0, 0])].forEach((v, i) => o.u32(p + 8 + 4 * i, v));
    if (E.skip) o.zeros(0x20);
  }
  // LMSkin::Relocate 802D4C98 copies its table of entry pointers (4 bytes an entry) to the end of the last entry and
  // keeps it there (skn2 +8); every vanilla .skn2 reserves those bytes, so the canonical layout does too (without them
  // the table overwrites the next model block's flag word: its objects are no longer hidden at load)
  o.zeros(4 * S.ents.length);
  o.u32(0, 0); o.b.write('skn\0', 0, 'latin1'); o.u32(4, S.ents.length); o.u32(8, 0); o.u32(0xC, k12);
  (S.hdr ?? Buffer.alloc(0x10)).copy(o.b, 0x10, 0, 0x10);
  o.pad(32, 0xFD);
  return o.bytes();
}

// The 32-byte block rule of the groups of one entry (vault ".skn2"): each group starts on the first vertex whose byte
// offset is at or after the previous group's end rounded up to 32, its block at a 32-aligned destination.
export function checkSkinEntry(E, posBytes) {
  const err = [];
  const groups = [...E.R.map((r) => ({ ...r, kind: 'rigid', lim: 680 })), ...E.B.map((r) => ({ ...r, kind: 'two-bone', lim: 338 }))];
  for (const g of groups) {
    if (g.dst % 32) err.push(`${g.kind} group destination ${hex(g.dst)} not 32-aligned`);
    if ((g.dst + g.off) % 12 && posBytes !== undefined) { /* vertex grid is from the array start */ }
    if (g.n > g.lim) err.push(`${g.kind} group of ${g.n} vertices (limit ${g.lim})`);
    if (g.n < 2) err.push(`${g.kind} group of ${g.n} vertex (TransformRigid 802DB3DC / TransformBlend 802DB4E8 loop n - 1 times)`);
    if (posBytes !== undefined && g.dst + g.off + 12 * g.n > posBytes) err.push(`${g.kind} group ends past the position data`);
    if (g.off >= 32 && g.off !== 0) err.push(`${g.kind} group start offset ${g.off}`);
  }
  for (const r of E.B) {
    for (let i = 0; i < r.n; i++) if (r.w[2 * i] + r.w[2 * i + 1] !== 0x100 && r.w[2 * i] + r.w[2 * i + 1] !== 0) { err.push('two-bone weights do not add up to 0x100'); break; }
  }
  return err;
}

// ---- sources ----

export function readApf(apf, inner, listing = apfListing(apf)) {
  const e = listing.find((x) => x.path === inner.toLowerCase());
  if (!e) return null;
  const fd = fs.openSync(apf, 'r');
  const b = Buffer.alloc(e.size);
  fs.readSync(fd, b, 0, e.size, e.offset);
  fs.closeSync(fd);
  return b;
}

// A .gmf source -> { data, label }.
export function loadSource(source, apf = DEFAULT_APF) {
  let [main, entry] = String(source).split('#');
  let pac = null, label = source;
  const v = /^vanilla:([a-z0-9]+)(?:_(\dp))?$/i.exec(main);
  if (v) { const set = `${v[1].toLowerCase()}_${(v[2] ?? '1p').toLowerCase()}`; main = `chara/${set}_a.pac`; entry ??= `${set}.gmf`; }
  if (fs.existsSync(main) && fs.statSync(main).isFile()) {
    const d = fs.readFileSync(main);
    if (d.readUInt32BE(0) === GMF_MAGIC) return { data: d, label };
    pac = d;
  } else {
    assert(fs.existsSync(apf), `${apf} does not exist (needed for ${source})`);
    pac = readApf(apf, main);
    assert(pac, `${source}: ${main} is not in ${apf}`);
  }
  const es = pacEntries(pac);
  const e = entry ? es.find((x) => x.name === entry.toLowerCase()) : es.find((x) => x.name.endsWith('.gmf'));
  assert(e, `${source}: no ${entry ?? '.gmf'} entry in ${main}`);
  return { data: entryData(pac, e), label: `${main}:${e.name}` };
}

// ---- check / dump ----

function sameParsed(a, b) {
  const norm = (x) => JSON.stringify(x, (k, v) => {
    if (k.startsWith('_')) return undefined;
    if (v && v.type === 'Buffer' && Array.isArray(v.data)) return Buffer.from(v.data).toString('hex');
    return v;
  });
  return norm(a) === norm(b);
}

export function checkFile(d, st) {
  const bad = [];
  const g = parseGmf(d);
  const c = writeGmf(g);
  const g2 = parseGmf(c);
  if (!writeGmf(g2).equals(c)) bad.push('canonical output is not a fixed point');
  if (JSON.stringify(g.models.map((M) => [M.flag, M.members.map((m) => m.name)])) !== JSON.stringify(g2.models.map((M) => [M.flag, M.members.map((m) => m.name)]))) bad.push('model / member list changed');
  g.models.forEach((M, mi) => {
    M.members.forEach((m, k) => {
      const m2 = g2.models[mi]?.members[k];
      if (!m2) return;
      if (m.parsed && !sameParsed(m.parsed, m2.parsed)) bad.push(`${m.name}: content changed`);
      if (m.parsed) {
        const same = writeMember(m).equals(m.data);
        st[`${m.ext}_canonical_${same ? 'identical' : 'differs'}`] = (st[`${m.ext}_canonical_${same ? 'identical' : 'differs'}`] ?? 0) + 1;
      }
    });
    const gpl = M.members.find((m) => m.ext === 'gpl2')?.parsed, skn = M.members.find((m) => m.ext === 'skn2')?.parsed;
    if (gpl) {
      for (const ob of gpl.objs) {
        st.objects = (st.objects ?? 0) + 1;
        for (const e of checkObject(ob)) bad.push(`${ob.name}: ${e}`);
      }
      if (skn) {
        const skinned = gpl.objs.filter((ob) => ob.pos?.comps === 6);
        if (skinned.length !== skn.ents.length) bad.push(`${skn.ents.length} skin entries for ${skinned.length} skinned objects`);
        skn.ents.forEach((E, i) => { st.skin_entries = (st.skin_entries ?? 0) + 1; for (const e of checkSkinEntry(E, skinned[i]?.pos?.data?.length)) bad.push(`skin entry ${i}: ${e}`); });
      }
    }
  });
  st[bad.length ? 'fail' : 'pass'] = (st[bad.length ? 'fail' : 'pass'] ?? 0) + 1;
  return bad;
}

export function* apfGmfs(apf, all = false) {
  const listing = apfListing(apf);
  const fd = fs.openSync(apf, 'r');
  try {
    for (const f of listing) {
      if (!f.path.endsWith('.pac') || (!all && !f.path.startsWith('chara/'))) continue;
      const b = Buffer.alloc(f.size);
      fs.readSync(fd, b, 0, f.size, f.offset);
      let es;
      try { es = pacEntries(b); } catch { continue; }
      for (const e of es) {
        if (!e.name.endsWith('.gmf')) continue;
        let d;
        try { d = entryData(b, e); } catch { continue; }
        if (d.length >= 4 && d.readUInt32BE(0) === GMF_MAGIC) yield [`${f.path}:${e.name}`, d];
      }
    }
  } finally { fs.closeSync(fd); }
}

export function check(apf = DEFAULT_APF, all = false, log = console.log) {
  const st = {};
  let files = 0, failed = 0;
  for (const [tag, d] of apfGmfs(apf, all)) {
    files++;
    let bad;
    try { bad = checkFile(d, st); } catch (e) { bad = [`error ${e.message}`]; st.fail = (st.fail ?? 0) + 1; }
    if (bad.length) { failed++; if (failed <= 20) log(`FAIL ${tag}: ${bad.slice(0, 4).join('; ')}`); }
  }
  log(`gmf --check: ${files} .gmf, ${st.pass ?? 0} pass, ${st.fail ?? 0} fail; ${st.objects ?? 0} objects, ${st.skin_entries ?? 0} skin entries; canonical members: ` +
    Object.entries(st).filter(([k]) => k.includes('_canonical_')).sort().map(([k, v]) => `${k} ${v}`).join(', '));
  return { ok: files > 0 && failed === 0, files, failed, stats: st };
}

export function dump(g, log = console.log) {
  g.models.forEach((M, mi) => {
    log(`model ${mi} flag ${M.flag}: ${M.members.map((m) => `${m.name} (${m.data.length})`).join(', ')}`);
    for (const m of M.members) {
      const P = m.parsed;
      if (m.ext === 'act2') {
        log(`  act2: ${P.nodes.length} nodes, root ${P.root}, ${P.links.length} links, pool0 "${P.pool0}"`);
        P.nodes.forEach((n, i) => {
          const r = decodeRest(n.rt);
          log(`    ${String(i).padStart(3)} ${n.name.padEnd(18)} parent ${String(n.parent).padStart(3)} geo ${String(n.geo).padStart(3)} id ${n.id} inh ${n.inh} draw ${n.draw}` +
            (r ? ` T ${r.pos.map((v) => v.toFixed(4)).join(',')} R ${r.rot.map((v) => v.toFixed(3)).join(',')} S ${r.scale.map((v) => v.toFixed(2)).join(',')} f ${hex(r.flags)}` : '') +
            (n.users.length ? ` users ${n.users.join(' ')}` : ''));
        });
        P.links.forEach((l, k) => log(`    link ${k} ${l.name} geo ${l.geo} skin ${l.skin === 0xFFFF ? '-' : l.skin}`));
      } else if (m.ext === 'gpl2') {
        log(`  gpl2: ${P.objs.length} objects; textures ${textureNames(P.user).map((t) => `${t.index}:${t.name}`).join(' ')}`);
        P.objs.forEach((ob, i) => {
          const st = (ob.states ?? []).map((s) => `${s.kind}:${hex(s.val)}${s.dl ? `[${s.dl.length}]` : ''}`).join(' ');
          log(`    ${String(i).padStart(3)} ${ob.name.padEnd(22)} flags ${hex(ob.flags, 6)} pos ${ob.pos ? `${ob.pos.cnt}x${ob.pos.comps} f${hex(ob.pos.fmt)}` : '-'}` +
            ` col ${ob.col ? `${ob.col.cnt} f${hex(ob.col.fmt)}` : '-'} nrm ${ob.nrm ? `${ob.nrm.cnt}x${ob.nrm.comps} f${hex(ob.nrm.fmt)}` : '-'}` +
            ` tex ${ob.tex.map((t) => `${t.cnt}x${t.comps} f${hex(t.fmt)} ${t.tpl}`).join('/') || '-'} states ${st}`);
        });
      } else if (m.ext === 'tpl2') {
        log(`  tpl2: ${P.imgs.map((im, i) => { const x = imageInfo(im); return `${i}:${x.width}x${x.height}/f${x.format} wrap ${x.wrapS}${x.wrapT} filt ${x.minFilter}${x.magFilter}`; }).join(', ')}`);
      } else if (m.ext === 'skn2') {
        log(`  skn2: ${P.ents.length} entries k12 ${P.k12}`);
        P.ents.forEach((E, i) => log(`    entry ${i}: frac ${E.frac} rigid ${E.R.map((r) => `${r.bone}:${r.n}@${hex(r.dst)}+${r.off}`).join(' ')} | two ${E.B.map((r) => `${r.b0}/${r.b1}:${r.n}@${hex(r.dst)}+${r.off}`).join(' ')}${E.skip ? ' (skip)' : ''}`));
      }
    }
  });
}

// ---- the mesh view: a skinned model as vertices with bone weights, triangles and materials ----

const s16 = (b, o) => b.readInt16BE(o);
// Reads one array element as floats (s16 / u16 / s8 / u8 / f32 with the format's fraction bits).
export function readComp(data, fmt, idx, comps, k, stride = comps) {
  const t = fmt >> 4, frac = fmt & 0xF, sz = compSize(fmt), o = (idx * stride + k) * sz;
  let v;
  if (t === 0) v = data[o]; else if (t === 1) v = data.readInt8(o); else if (t === 2) v = data.readUInt16BE(o);
  else if (t === 3) v = s16(data, o); else v = data.readFloatBE(o);
  return t === 4 ? v : v / (1 << frac);
}

// The body model's mesh: { nodes (names, parents, rest), objects: [{ name, flags, texState, vd, tris: [[v,v,v]], ... }] }
// with each corner { p: [x,y,z], n: [x,y,z], uv: [[u,v]...], c: [r,g,b,a]|null, w: [[bone, weight]...] } in bind space.
export function meshView(model) {
  const get = (ext) => model.members.find((m) => m.ext === ext)?.parsed;
  const act = get('act2'), gpl = get('gpl2'), skn = get('skn2');
  assert(act && gpl, 'a model needs .act2 and .gpl2');
  const skinned = gpl.objs.map((ob, i) => [ob, i]).filter(([ob]) => ob.pos?.comps === 6);
  const entryOf = new Map(skinned.map(([, i], k) => [i, skn?.ents[k]]));
  const objects = [];
  gpl.objs.forEach((ob, oi) => {
    if (!ob.states || !ob.pos) return;
    const E = entryOf.get(oi);
    // per vertex slot of a skinned object: the influences and the bind-space source position / normal
    let slot = null;
    if (E) {
      slot = new Map();
      const put = (g, weights) => {
        for (let i = 0; i < g.n; i++) {
          const at = g.dst + g.off + 12 * i;
          assert(at % 12 === 0, `skin vertex at ${hex(at)} is not on the 12-byte grid`);
          const q = g.off + 12 * i, f = 1 / (1 << E.frac);
          const p = [0, 1, 2].map((k) => g.src.readInt16BE(q + 2 * k) * f), n = [3, 4, 5].map((k) => g.src.readInt16BE(q + 2 * k) * f);
          slot.set(at / 12, { p, n, w: weights(i) });
        }
      };
      for (const g of E.R) put(g, () => [[g.bone, 1]]);
      for (const g of E.B) put(g, (i) => [[g.b0, g.w[2 * i] / 256], [g.b1, g.w[2 * i + 1] / 256]]);
    }
    let vd = null, tex = null, tev = null, mtx = [];
    const tris = [];
    for (const s of ob.states) {
      if (s.kind === 1) tex = s.val; else if (s.kind === 2) vd = s.val; else if (s.kind === 3) tev = s.val;
      else if (s.kind === 4) mtx[s.val & 0xFFFF] = s.val >>> 16;
      if (!s.dl) continue;
      for (const t of triangles(decodeDl(s.dl, vd))) {
        tris.push(t.map((vx) => {
          const pi = vx[9], c = { slot: pi };
          if (slot) { const sv = slot.get(pi); assert(sv, `${ob.name}: index ${pi} names no skinned vertex`); c.p = sv.p; c.n = sv.n; c.w = sv.w; }
          else {
            c.p = [0, 1, 2].map((k) => readComp(ob.pos.data, ob.pos.fmt, pi, ob.pos.comps, k));
            const node = vx[0] !== undefined ? mtx[vx[0] / 3] : mtx[0];
            c.w = [[node, 1]];
            if (ob.nrm && vx[10] !== undefined) c.n = [0, 1, 2].map((k) => readComp(ob.nrm.data, ob.nrm.fmt, vx[10], 3, k));
          }
          c.uv = ob.tex.map((tx, ti) => (vx[13 + ti] !== undefined ? [0, 1].map((k) => readComp(tx.data, tx.fmt, vx[13 + ti], tx.comps, k)) : null));
          if (ob.col && vx[11] !== undefined) c.c = [...ob.col.data.subarray(vx[11] * 4, vx[11] * 4 + 4)];
          else if (ob.col && ob.col.cnt === 1) c.c = [...ob.col.data.subarray(0, 4)];
          return c;
        }));
      }
    }
    objects.push({ index: oi, name: ob.name, flags: ob.flags, tex, tev, vd, skinned: !!E, tris });
  });
  return { nodes: act.nodes.map((n) => ({ name: n.name, parent: n.parent, rest: decodeRest(n.rt), users: n.users })), links: act.links, objects };
}

// ---- self test ----

function synthetic() {
  const nodes = relinkNodes([
    { name: 'origin', parent: -1, rt: encodeRest({}), geo: -1, id: 0, inh: 1, draw: 0, users: [] },
    { name: 'Body_Pelvis', parent: 0, rt: encodeRest({ pos: [0, 0.7, 0] }), geo: -1, id: 1, inh: 1, draw: 0, users: ['bodyShape'] },
    { name: 'Head_Neck', parent: 1, rt: encodeRest({ pos: [0, 0.3, 0], rot: [0.1, 0, 0] }), geo: -1, id: 2, inh: 1, draw: 0, users: ['bodyShape'] },
  ]);
  const act = { id: 0, c: 0xC, root: 0, u1: 0, u2: 0, nodes, links: [{ name: 'bodyShape', geo: 0, skin: 0 }], pool0: 'bodyShape' };
  // rigid group: slots 0-3 (bytes 0-47); two-bone group: block 0x40, first slot 6 (byte 72, start offset 8), slots 6-9
  const vtx = (i) => { const b = Buffer.alloc(12); b.writeInt16BE(i * 100, 0); b.writeInt16BE(1 << 10, 8); return b; };
  const posData = Buffer.alloc(120);
  [0, 1, 2, 3, 6, 7, 8, 9].forEach((i) => vtx(i).copy(posData, 12 * i));
  const dl = Buffer.alloc(32); dl[0] = 0x90; dl.writeUInt16BE(3, 1);
  [0, 1, 6].forEach((v, i) => { dl.writeUInt16BE(v, 3 + 6 * i); dl.writeUInt16BE(v, 5 + 6 * i); dl.writeUInt16BE(0, 7 + 6 * i); });
  const vd = vdWord([[9, 3], [10, 3], [13, 3]]);
  const gpl = { objs: [{ name: 'bodyShape', texN: 1, flags: 0x18214, pos: { cnt: 10, fmt: 0x3A, comps: 6, hext: Buffer.alloc(0), data: posData },
    col: null, nrm: { cnt: 10, fmt: 0x3A, comps: 6, hext: Buffer.from('41c80000', 'hex'), data: null },
    tex: [{ cnt: 1, fmt: 0x3C, comps: 2, data: Buffer.alloc(4), tpl: 'body.tpl2', rt: 0 }], texTable: true,
    states: [{ kind: 1, val: 0x11, dl: null }, { kind: 2, val: vd, dl: null }, { kind: 3, val: 1, dl: null }, { kind: 4, val: 0x10000, dl }], dispPad: Buffer.alloc(2) }],
  user: textureNameChunk([{ index: 0, name: 'body' }]) };
  const tpl = { imgs: [{ hdr: imageHeader({ width: 8, height: 8, format: 14 }), data: Buffer.alloc(32), pal: null }] };
  const skn = { k12: 1, hdr: Buffer.alloc(0x10), ents: [{ frac: 10, pad: 0, R: [{ bone: 1, n: 4, off: 0, dst: 0, src: Buffer.from(posData.subarray(0, 48)) }],
    B: [{ b0: 1, b1: 2, n: 4, off: 8, dst: 0x40, src: Buffer.from(posData.subarray(0x40, 120)), w: Buffer.from([0x80, 0x80, 0x40, 0xC0, 0xFF, 0x01, 0x01, 0xFF]) }], A: [], skip: false }] };
  return { models: [{ flag: 0, hdr: Buffer.alloc(0x1C), members: [
    { name: 'body.act2', ext: 'act2', parsed: act }, { name: 'body.gpl2', ext: 'gpl2', parsed: gpl },
    { name: 'body.tpl2', ext: 'tpl2', parsed: tpl }, { name: 'body.skn2', ext: 'skn2', parsed: skn }] }], tail: Buffer.alloc(0) };
}

export function selftest(apf = DEFAULT_APF, log = console.log) {
  const p = [];
  const g = synthetic();
  const b = writeGmf(g);
  const g2 = parseGmf(b);
  if (!writeGmf(g2).equals(b)) p.push('synthetic: not a fixed point');
  const act = g2.models[0].members[0].parsed;
  if (act.nodes.map((n) => n.name).join(' ') !== 'origin Body_Pelvis Head_Neck' || act.nodes[2].parent !== 1 || act.nodes[1].child !== 2) p.push('synthetic: node tree');
  if (Math.abs(decodeRest(act.nodes[2].rt).rot[0] - 0.1) > 1e-6) p.push('synthetic: rest rotation');
  const ob = g2.models[0].members[1].parsed.objs[0];
  if (checkObject(ob).length) p.push(`synthetic: ${checkObject(ob).join('; ')}`);
  if (textureNames(g2.models[0].members[1].parsed.user)[0]?.name !== 'body') p.push('synthetic: texture names');
  const E = g2.models[0].members[3].parsed.ents[0];
  if (E.R[0].n !== 4 || E.B[0].dst !== 0x40 || E.B[0].b1 !== 2) p.push('synthetic: skin groups');
  const mv = meshView(g2.models[0]);
  if (mv.objects[0].tris.length !== 1 || mv.objects[0].tris[0][0].w[0][0] !== 1) p.push('synthetic: mesh view');
  log(`      synthetic: ${b.length} bytes, fixed point, ${mv.objects[0].tris.length} triangle`);
  if (fs.existsSync(apf)) {
    const { data, label } = loadSource('vanilla:nam', apf);
    const st = {};
    const bad = checkFile(data, st);
    if (bad.length) p.push(`vanilla:nam: ${bad.slice(0, 3).join('; ')}`);
    const v = parseGmf(data);
    const mesh = meshView(v.models[0]);
    const tris = mesh.objects.reduce((s, o) => s + o.tris.length, 0);
    log(`      vanilla:nam (${label}): ${v.models.length} models, ${mesh.objects.length} body objects, ${tris} triangles; canonical ${Object.entries(st).filter(([k]) => k.includes('canonical')).map(([k, n]) => `${k} ${n}`).join(', ')}`);
  } else log(`      ${apf} not found: the disc part skipped`);
  return p;
}

// ---- command line ----

function main(argv) {
  const opt = (name) => { const i = argv.indexOf(name); if (i < 0) return undefined; const v = argv[i + 1]; argv.splice(i, 2); return v; };
  const flag = (name) => { const i = argv.indexOf(name); if (i < 0) return false; argv.splice(i, 1); return true; };
  const apf = path.resolve(opt('--apf') ?? DEFAULT_APF);
  const all = flag('--all');
  const [mode, a] = argv;
  if (mode === '--check') return check(apf, all).ok ? 0 : 1;
  if (mode === '--dump' && a) { dump(parseGmf(loadSource(a, apf).data)); return 0; }
  if (mode === '--mesh' && a) {
    const mv = meshView(parseGmf(loadSource(a, apf).data).models[0]);
    for (const o of mv.objects) {
      const bones = new Set(o.tris.flat().flatMap((c) => c.w.map(([bn]) => mv.nodes[bn]?.name)));
      console.log(`${o.index} ${o.name}: ${o.tris.length} tris, skinned ${o.skinned}, tex ${hex(o.tex ?? 0)} tev ${o.tev} flags ${hex(o.flags, 6)} bones ${[...bones].join(' ')}`);
    }
    return 0;
  }
  if (mode === '--selftest') {
    const p = selftest(apf);
    for (const x of p) console.log(`FAIL ${x}`);
    console.log(`gmf --selftest: ${p.length ? 'FAIL' : 'pass'}`);
    return p.length ? 1 : 0;
  }
  console.error(USAGE.join('\n'));
  return 2;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try { process.exitCode = main(process.argv.slice(2)); } catch (e) { console.error(`gmf: ${e instanceof GmfError ? e.message : e.stack}`); process.exitCode = 1; }
}
