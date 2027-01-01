#!/usr/bin/env node
// hsdc: stage collision (`<stage>_hit.hsd`, pack entry type 0x2A) reader, writer, OBJ export and OBJ build.
//   node tools/hsdc.mjs --check [--apf <oga2.apf>]
//   node tools/hsdc.mjs --export <source> <out.obj> [--apf <oga2.apf>]
//   node tools/hsdc.mjs --build <in.obj> <out.hsd> [--like <source>] [--apf <oga2.apf>]
//   node tools/hsdc.mjs --query <source> <x> <z> [--apf <oga2.apf>]
//   node tools/hsdc.mjs --selftest [--apf <oga2.apf>]
//
// <source> is a .hsd file, a .pac file (its _hit.hsd entry), an archive path of oga2.apf (`stage/arb_a_0.pac`) or
// `vanilla:<pack stem>` (`vanilla:arb_a` = stage/arb_a_0.pac). --apf defaults to data/extract/files/oga2.apf.
//
// A Node port of programs/ModResearch/r4/hsd.py (docs/mod-system-phase5.md H10, step 7); the layout is the vault's
// references/stage-collision "_hit.hsd layout" and "Layout order (byte-identical rebuild)". It is an offline modder
// tool: the runtime serves the file a mod ships (a pack edit `op = "replace"`), it never runs this.
//
// --check  reads and writes back every _hit.hsd of the stage packs of oga2.apf and compares byte for byte: the 34 files
//          of the stage file table and 13 more are identical; the 17 files of the older layout (header +0x9C = 0xC8,
//          packs without a letter: arb_0, dbg1_0 ...) are reported as not supported, as hsd.py does. Exit 1 on a
//          difference or when the identical count is not 47.
// --export writes an OBJ: `o part<n>` per part (0 the root, then the sub-parts depth first), `v x y z` per vertex,
//          `g k<kind>_m<material>` before the faces of that kind and material, `f` with 1-based global indices.
//          `# hsdc part <n> parent <p> kind <k>` and `# hsdc like <source>` comments carry what --build needs.
// --build  writes a .hsd from such an OBJ (any OBJ whose faces have 3 or 4 vertices; a face outside a `g k<k>_m<m>`
//          group is kind 1, material 0; parts other than part0 become sub-parts of the root, or of the part their
//          `# hsdc part` comment names; a stage that reuses a base's hook functions keeps the base's sub-part order).
//          Derived: per-face normals (cross product of the edges from vertex 0, deduplicated), centroids, the bounding
//          box, the grid (the like file's width, depth, cell size and offset per part; 48 x 48 of 1.0 from -24
//          otherwise), list A (floor faces, kinds 1 and 4) and list B (walls, kinds 2 and 5) of each cell: every face
//          whose xz footprint meets the cell grown by 5 % of the cell size on each side (the rule of all 47 vanilla
//          files), in face order; the cell map row by row (z outer, x inner); an empty list's offset the current
//          position (as in every vanilla file); the corner heights (the highest list A face over the corner, else
//          -FLT_MAX), header +0x40 / +0x44 their maximum / minimum (as in all 137 vanilla parts); per cell the highest /
//          lowest corner, +0x02 = 1 with a floor else 0, method 4 with a floor else 5 (the faces, not the corners),
//          flags 1 | 2 with walls | 0x14 without a floor at every corner, +0x08 / +0x0C the highest / lowest y of its
//          list A faces clipped to the cell (list B without a floor). Per-vertex records: x, y, z, 0, 0xFFFF. From the
//          like file's part of the same index (--like, or the OBJ's `# hsdc like` comment): the grid, part kind +0x82,
//          +0x9C and +0xA0; without one a root gets 0 / 0x00241FC0 / 0x7C80ACB2, a sub-part its OBJ kind (4 by default)
//          / 0x800 / 0. Model-node bindings, the 0x4C records and dome indexes are not built (only the dome parts of
//          arp_a / arp_b have nodes). +0x104 stays 0 (HitStage::Relocate 8013AAF0 sets bit 31).
// --query  prints the height, kind and material of the ground under (x, z) by the tool's own method-4 query: the
//          highest list A face of the cell whose triangle fan (from vertex 0) holds the point, over all parts; none ->
//          list B of the cell. Used by --selftest to compare a rebuilt file with the vanilla one.
// --selftest exports stage/arb_a_0.pac's collision, builds it back and compares the floor query on a 0.25 grid over
//          the root's grid; every point within 0.001 or the test fails. Then the same after raising every vertex by 2.0:
//          every point 2.0 higher.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { apfListing, pacEntries, entryData } from './fsm.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const DEFAULT_APF = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');

const USAGE = [
  'node tools/hsdc.mjs --check [--apf <oga2.apf>]',
  'node tools/hsdc.mjs --export <source> <out.obj> [--apf <oga2.apf>]',
  'node tools/hsdc.mjs --build <in.obj> <out.hsd> [--like <source>] [--apf <oga2.apf>]',
  'node tools/hsdc.mjs --query <source> <x> <z> [--apf <oga2.apf>]',
  'node tools/hsdc.mjs --selftest [--apf <oga2.apf>]',
];

const al = (x, a = 16) => (x + a - 1) & ~(a - 1);
const OLDER = 0xC8;

// ---- read / write (hsd.py) ----

export function isOlder(d) { return d.readUInt32BE(0x9C) === OLDER; }

export function read(d) {
  if (isOlder(d)) throw new Error('older .hsd layout (header +0x9C = 0xC8): not supported');
  const u8 = (o) => d[o], u16 = (o) => d.readUInt16BE(o), u32 = (o) => d.readUInt32BE(o);
  const raw = (o, n) => Buffer.from(d.subarray(o, o + n));
  const part = (h) => {
    const P = { hdr: raw(h, 0x110) };
    P.vtx = raw(u32(h + 4), u16(h) * 12);
    P.nrm = raw(u32(h + 0x2C), u16(h + 0x28) * 12);
    P.face = raw(u32(h + 0x34), u16(h + 0x30) * 0x38);
    P.hgt = raw(u32(h + 0x3C), u16(h + 0x38) * 4);
    const nc = u16(h + 0x48), co = u32(h + 0x4C);
    P.cell = [];
    P.lists = [];
    for (let i = 0; i < nc; i++) P.cell.push(raw(co + i * 0x30, 0x30));
    for (let i = 0; i < nc; i++) {
      const c = co + i * 0x30;
      P.lists.push([[0x20, 0x24], [0x28, 0x2C]].map(([n, p]) => (u8(c + n) ? raw(u32(c + p), u8(c + n) * 2) : null)));
    }
    P.r4c = raw(u32(h + 0x54), u16(h + 0x50) * 0x4C);
    const n = u16(h + 0x58);
    P.nodes = [[0x5C, 0x30], [0x60, 0x30], [0x64, 0x30], [0x68, 4], [0x6C, 0x10], [0x70, 2]].map(([o, sz]) => raw(u32(h + o), n * sz));
    P.pv = raw(u32(h + 0x7C), u16(h + 0x78) * 0x1C);
    P.map = raw(u32(h + 0x84), u16(h + 0x80) * u32(h + 0x108) * 2);
    P.dome = null;
    if (u32(h + 0x88)) {
      const b = u32(h + 0x88), fixed = raw(b, 0x6710), A = [], B = [];
      const I = u16(b), K = u8(b + 2), J = u8(b + 3);
      for (let i = 0; i < I; i++) {
        for (let j = 0; j < J; j++) {
          for (let k = 0; k < K; k++) {
            const a = b + 0x1D0 + i * 0x360 + j * 0x48 + k * 0xC, n1 = u32(a);
            A.push(n1 ? raw(u32(a + 8), n1 * 2) : null);
            const q = b + 0x3E90 + i * 0x240 + j * 0x30 + k * 8, n2 = u32(q);
            B.push(n2 ? raw(u32(q + 4), n2 * 2) : null);
          }
        }
      }
      P.dome = { fixed, A, B, I, J, K };
    }
    const ns = u32(h + 0xA4), st = u32(h + 0xA8);
    P.sub = [];
    for (let k = 0; k < ns; k++) P.sub.push(part(u32(st + 4 * k)));
    return P;
  };
  return part(0);
}

export function write(P) {
  let out = Buffer.alloc(1 << 20);
  let size = 0;
  const put = (b, align = 16) => {
    const o = size, end = al(size + b.length, align);
    if (end > out.length) { const grown = Buffer.alloc(Math.max(end, out.length * 2)); out.copy(grown, 0, 0, size); out = grown; }
    Buffer.from(b).copy(out, size);
    out.fill(0, size + b.length, end);
    size = end;
    return o;
  };
  const w32at = (o, v) => { out.writeUInt32BE(v >>> 0, o); };
  const emit = (P) => {
    const h = put(P.hdr);
    const H = Buffer.from(P.hdr);
    const w32 = (o, v) => H.writeUInt32BE(v >>> 0, o);
    w32(4, put(P.vtx)); w32(0x2C, put(P.nrm)); w32(0x34, put(P.face)); w32(0x3C, put(P.hgt));
    const co = put(Buffer.concat(P.cell)); w32(0x4C, co);
    P.lists.forEach(([la, lb], i) => {
      const c = co + i * 0x30;
      for (const [l, po] of [[la, 0x24], [lb, 0x2C]]) w32at(c + po, l !== null ? put(l) : size);
    });
    w32(0x54, P.r4c.length ? put(P.r4c) : 0);
    [0x5C, 0x60, 0x64, 0x68, 0x6C, 0x70].forEach((o, k) => w32(o, put(P.nodes[k])));
    w32(0x7C, put(P.pv)); w32(0x84, put(P.map));
    if (P.dome) {
      const { fixed, A, B, I, J, K } = P.dome;
      const b = put(fixed); w32(0x88, b);
      let n = 0;
      for (let i = 0; i < I; i++) for (let j = 0; j < J; j++) for (let k = 0; k < K; k++) {
        const l = A[n++];
        if (l !== null) { const o = put(l); w32at(b + 0x1D0 + i * 0x360 + j * 0x48 + k * 0xC + 8, o); }
      }
      n = 0;
      for (let i = 0; i < I; i++) for (let j = 0; j < J; j++) for (let k = 0; k < K; k++) {
        const l = B[n++];
        if (l !== null) { const o = put(l); w32at(b + 0x3E90 + i * 0x240 + j * 0x30 + k * 8 + 4, o); }
      }
    }
    const st = put(Buffer.alloc(Math.max(0x20, al(4 * P.sub.length, 0x20)))); w32(0xA8, st);
    H.copy(out, h);
    P.sub.forEach((S, k) => { const so = emit(S); w32at(st + 4 * k, so); });
    return h;
  };
  emit(P);
  return Buffer.from(out.subarray(0, size));
}

// ---- sources ----

// Every stage pack of oga2.apf with its _hit.hsd entries: [{ pack, name, data }] (entries by name, the later one of two
// equal names winning, as extract.py writes them).
export function stageCollisions(apf) {
  const listing = apfListing(apf);
  const fd = fs.openSync(apf, 'r');
  const out = [];
  try {
    for (const f of listing) {
      if (!f.path.startsWith('stage/') || !f.path.endsWith('.pac')) continue;
      const d = Buffer.alloc(f.size);
      fs.readSync(fd, d, 0, f.size, f.offset);
      const byName = new Map();
      for (const e of pacEntries(d)) if (e.name.endsWith('_hit.hsd')) byName.set(e.name, e);
      for (const e of byName.values()) out.push({ pack: f.path, name: e.name, data: entryData(d, e) });
    }
  } finally {
    fs.closeSync(fd);
  }
  return out;
}

function packCollision(d, shown) {
  const e = pacEntries(d).filter((x) => x.name.endsWith('_hit.hsd') || x.type === 0x2A).pop();
  if (!e) throw new Error(`${shown} has no _hit.hsd entry`);
  return entryData(d, e);
}

// A .hsd file, a .pac file, an archive path of oga2.apf or vanilla:<stem> -> the collision bytes.
export function loadSource(source, apf = DEFAULT_APF) {
  if (fs.existsSync(source) && fs.statSync(source).isFile()) {
    const d = fs.readFileSync(source);
    return d.toString('latin1', 8, 16) === 'FSM_v1.2' ? packCollision(d, source) : d;
  }
  const inner = source.startsWith('vanilla:') ? `stage/${source.slice(8)}_0.pac` : source.replaceAll('\\', '/');
  const f = apfListing(apf).find((x) => x.path === inner.toLowerCase());
  if (!f) throw new Error(`${source}: no such file, and no ${inner} in ${apf}`);
  const fd = fs.openSync(apf, 'r');
  const d = Buffer.alloc(f.size);
  fs.readSync(fd, d, 0, f.size, f.offset);
  fs.closeSync(fd);
  return packCollision(d, `${apf}:${inner}`);
}

// ---- --check ----

export function check(apf = DEFAULT_APF, log = console.log) {
  let ok = 0, bad = 0, older = 0;
  for (const { pack, name, data } of stageCollisions(apf)) {
    if (isOlder(data)) { older++; log(`older layout (not supported) ${pack}:${name}`); continue; }
    const w = write(read(data));
    if (w.equals(data)) { ok++; continue; }
    bad++;
    let i = 0;
    while (i < Math.min(w.length, data.length) && w[i] === data[i]) i++;
    log(`DIFF ${pack}:${name} ${data.length} ${w.length} first at 0x${i.toString(16)}`);
  }
  log(`hsdc --check: identical ${ok}, different ${bad}, older layout ${older}`);
  return { ok, bad, older };
}

// ---- geometry: parts as plain data ----

const FLT_MAX = 3.4028234663852886e38;
const f32 = Math.fround;
const FLOOR = new Set([1, 4]), WALL = new Set([2, 5]);

// A read part as { verts: [[x, y, z]], faces: [{ vi, kind, mat }], kind, sub: [...] } (what the OBJ carries).
export function geometry(P) {
  const H = P.hdr;
  const verts = [];
  for (let i = 0; i < H.readUInt16BE(0); i++) verts.push([0, 4, 8].map((k) => P.vtx.readFloatBE(i * 12 + k)));
  const faces = [];
  for (let i = 0; i < H.readUInt16BE(0x30); i++) {
    const o = i * 0x38, n = P.face.readUInt32BE(o) & 15;
    faces.push({ vi: [0, 1, 2, 3].slice(0, n).map((k) => P.face.readUInt16BE(o + 4 + 2 * k)), kind: P.face[o + 0xE], mat: P.face[o + 0xF] });
  }
  return { verts, faces, kind: H.readUInt16BE(0x82), sub: P.sub.map(geometry) };
}

// Parts in OBJ order: the root, then the sub-parts depth first, each with its parent's index.
function flatten(G) {
  const out = [];
  const walk = (g, parent) => { const n = out.length; out.push({ g, parent }); g.sub.forEach((s) => walk(s, n)); };
  walk(G, -1);
  return out;
}

export function toObj(G, likeShown = '') {
  const lines = ['# hsdc export (tools/hsdc.mjs): one `o part<n>` per collision part, faces in `g k<kind>_m<material>` groups',
    '# kinds: 1 floor, 2 wall, 4 floor (mixed), 5 invisible wall; materials: vault references/stage-collision "Materials"'];
  if (likeShown) lines.push(`# hsdc like ${likeShown}`);
  let base = 1;
  for (const [n, { g, parent }] of flatten(G).entries()) {
    lines.push(`# hsdc part ${n} parent ${parent} kind ${g.kind}`, `o part${n}`);
    for (const v of g.verts) lines.push(`v ${v.map((x) => +x.toPrecision(9)).join(' ')}`);
    let group = '';
    for (const f of g.faces) {
      const name = `k${f.kind}_m${f.mat}`;
      if (name !== group) { lines.push(`g ${name}`); group = name; }
      lines.push(`f ${f.vi.map((i) => i + base).join(' ')}`);
    }
    base += g.verts.length;
  }
  return `${lines.join('\n')}\n`;
}

// OBJ -> the part tree. Vertices are global; each part keeps the vertices its faces use, in their first use order when
// they come from another part's range, else in file order.
export function fromObj(text) {
  const all = [];
  const parts = [];
  let cur = null, group = { kind: 1, mat: 0 }, like = null, pending = null;
  const start = (name) => { cur = { name, n: parts.length, parent: parts.length ? 0 : -1, kind: parts.length ? 4 : 0, first: all.length, faces: [] }; parts.push(cur); };
  for (const [ln, raw] of text.split(/\r?\n/).entries()) {
    const line = raw.trim();
    let m;
    if ((m = /^# hsdc like (.+)$/.exec(line))) { like = m[1].trim(); continue; }
    if ((m = /^# hsdc part (\d+) parent (-?\d+) kind (\d+)$/.exec(line))) { pending = { parent: +m[2], kind: +m[3] }; continue; }
    if (!line || line.startsWith('#')) continue;
    const [tag, ...a] = line.split(/\s+/);
    if (tag === 'o') {
      start(a.join(' '));
      if (pending) { cur.parent = cur.n === 0 ? -1 : pending.parent; cur.kind = pending.kind; pending = null; }
      group = { kind: 1, mat: 0 };
    } else if (tag === 'v') {
      if (!cur) start('part0');
      all.push(a.slice(0, 3).map(Number));
    } else if (tag === 'g') {
      m = /^k(\d+)_m(\d+)$/.exec(a[0] ?? '');
      group = m ? { kind: +m[1], mat: +m[2] } : { kind: 1, mat: 0 };
    } else if (tag === 'f') {
      if (!cur) start('part0');
      const vi = a.map((t) => { const i = parseInt(t.split('/')[0], 10); return i < 0 ? all.length + i : i - 1; });
      if (vi.length < 3 || vi.length > 4) throw new Error(`OBJ line ${ln + 1}: a face needs 3 or 4 vertices (has ${vi.length})`);
      if (vi.some((i) => !(i >= 0 && i < all.length))) throw new Error(`OBJ line ${ln + 1}: vertex index out of range`);
      if (group.kind > 255 || group.mat > 255) throw new Error(`OBJ line ${ln + 1}: kind and material are bytes`);
      cur.faces.push({ vi, kind: group.kind, mat: group.mat });
    }
  }
  if (!parts.length) throw new Error('the OBJ has no vertices');
  const ends = parts.map((p, i) => (i + 1 < parts.length ? parts[i + 1].first : all.length));
  const geo = parts.map((p, i) => {
    const map = new Map(), verts = [];
    for (let v = p.first; v < ends[i]; v++) { map.set(v, verts.length); verts.push(all[v]); }
    const faces = p.faces.map((f) => ({ ...f, vi: f.vi.map((v) => { if (!map.has(v)) { map.set(v, verts.length); verts.push(all[v]); } return map.get(v); }) }));
    return { verts, faces, kind: p.kind, sub: [] };
  });
  parts.forEach((p, i) => { if (i > 0) geo[p.parent >= 0 && p.parent < i ? p.parent : 0].sub.push(geo[i]); });
  return { root: geo[0], like };
}

// ---- build ----

const sub3 = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];

// Sutherland-Hodgman on the xz plane (y carried along): the part of `poly` inside [x0, x1] x [z0, z1]. Degenerate
// (vertical) polygons clip to their segment inside the box.
function clip(poly, x0, x1, z0, z1) {
  let pts = poly;
  for (const [axis, lim, keepAbove] of [[0, x0, true], [0, x1, false], [2, z0, true], [2, z1, false]]) {
    if (!pts.length) break;
    const inside = (p) => (keepAbove ? p[axis] >= lim - 1e-6 : p[axis] <= lim + 1e-6);
    const out = [];
    for (let i = 0; i < pts.length; i++) {
      const a = pts[i], b = pts[(i + 1) % pts.length];
      const ia = inside(a), ib = inside(b);
      if (ia) out.push(a);
      if (ia !== ib) {
        const t = (lim - a[axis]) / (b[axis] - a[axis]);
        out.push([a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), a[2] + t * (b[2] - a[2])]);
      }
    }
    pts = out;
  }
  return pts;
}

// The height of the face at (x, z) by its triangle fan from vertex 0 (GroundTestFace 80138B28), or null.
function faceHeight(V, f, x, z, eps = 1e-5) {
  const p0 = V[f.vi[0]];
  let best = null;
  for (let k = 1; k + 1 < f.vi.length; k++) {
    const p1 = V[f.vi[k]], p2 = V[f.vi[k + 1]];
    const d = (p1[0] - p0[0]) * (p2[2] - p0[2]) - (p2[0] - p0[0]) * (p1[2] - p0[2]);
    if (Math.abs(d) < 1e-12) continue;
    const u = ((x - p0[0]) * (p2[2] - p0[2]) - (p2[0] - p0[0]) * (z - p0[2])) / d;
    const v = ((p1[0] - p0[0]) * (z - p0[2]) - (x - p0[0]) * (p1[2] - p0[2])) / d;
    if (u < -eps || v < -eps || u + v > 1 + eps) continue;
    const y = p0[1] + u * (p1[1] - p0[1]) + v * (p2[1] - p0[1]);
    if (best === null || y > best) best = y;
  }
  return best;
}

const DEFAULT_GRID = { w: 48, d: 48, offX: 24, offZ: 24, sizeX: 1, sizeZ: 1 };
function gridOf(P) {
  const H = P.hdr;
  return { w: H.readUInt16BE(0x80), d: H.readUInt32BE(0x108), offX: H.readFloatBE(0x8C), offZ: H.readFloatBE(0x90),
    sizeX: H.readFloatBE(0x94), sizeZ: H.readFloatBE(0x98) };
}

// One part of a .hsd from geometry; `like` is the read part of the like file with the same index (or null).
function buildPart(g, like, isRoot, index) {
  const V = g.verts.map((v) => v.map(f32));
  if (!V.length || !g.faces.length) throw new Error(`part ${index} has no faces`);
  if (V.length > 0xFFFF || g.faces.length > 0xFFFF) throw new Error(`part ${index}: more than 65,535 vertices or faces`);
  const grid = like ? gridOf(like) : DEFAULT_GRID;
  const { w, d, offX, offZ, sizeX, sizeZ } = grid;
  // Normals: one per distinct face normal, in first use order.
  const normals = [], normalIndex = new Map();
  const face = Buffer.alloc(g.faces.length * 0x38);
  g.faces.forEach((f, i) => {
    const o = i * 0x38, P0 = V[f.vi[0]];
    const c = cross(sub3(V[f.vi[1]], P0), sub3(V[f.vi[2]], P0));
    const l = Math.hypot(...c) || 1;
    const nrm = c.map((x) => f32(x / l));
    const key = nrm.join(',');
    if (!normalIndex.has(key)) { normalIndex.set(key, normals.length); normals.push(nrm); }
    face.writeUInt32BE(f.vi.length, o);
    f.vi.forEach((v, k) => face.writeUInt16BE(v, o + 4 + 2 * k));
    face.writeUInt16BE(normalIndex.get(key), o + 0xC);
    face[o + 0xE] = f.kind;
    face[o + 0xF] = f.mat;
    for (let k = 0; k < 3; k++) face.writeFloatBE(f.vi.reduce((s, v) => s + V[v][k], 0) / f.vi.length, o + 0x20 + 4 * k);
  });
  // Cells: list A (floors) and list B (walls) by overlap of the face's xz footprint with the cell grown by 5 % of the
  // cell size on each side (the rule of all 47 vanilla files: 0.05 for cells of 1.0, 0.1667 for db6_a's 3.33).
  const gx = 0.05 * sizeX, gz = 0.05 * sizeZ;
  const lists = new Map();   // cell number -> { A, B: face indexes, ya, yb: the y of their footprints clipped to the cell }
  g.faces.forEach((f, i) => {
    const floor = FLOOR.has(f.kind), wall = WALL.has(f.kind);
    if (!floor && !wall) return;
    const poly = f.vi.map((v) => V[v]);
    const xs = poly.map((p) => p[0]), zs = poly.map((p) => p[2]);
    const ix0 = Math.max(0, Math.floor((Math.min(...xs) - gx + offX) / sizeX)), ix1 = Math.min(w - 1, Math.floor((Math.max(...xs) + gx + offX) / sizeX));
    const iz0 = Math.max(0, Math.floor((Math.min(...zs) - gz + offZ) / sizeZ)), iz1 = Math.min(d - 1, Math.floor((Math.max(...zs) + gz + offZ) / sizeZ));
    for (let iz = iz0; iz <= iz1; iz++) {
      for (let ix = ix0; ix <= ix1; ix++) {
        const x0 = ix * sizeX - offX, z0 = iz * sizeZ - offZ;
        const grown = clip(poly, x0 - gx, x0 + sizeX + gx, z0 - gz, z0 + sizeZ + gz);
        if (!grown.length) continue;
        const inCell = clip(poly, x0, x0 + sizeX, z0, z0 + sizeZ);
        const n = iz * w + ix;
        if (!lists.has(n)) lists.set(n, { A: [], B: [], ya: [], yb: [] });
        const L = lists.get(n);
        (floor ? L.A : L.B).push(i);
        for (const p of inCell.length ? inCell : grown) (floor ? L.ya : L.yb).push(p[1]);
      }
    }
  });
  // Corner heights: the highest floor face over the corner, else -FLT_MAX.
  const heights = new Float64Array((w + 1) * (d + 1)).fill(-FLT_MAX);
  for (let iz = 0; iz <= d; iz++) {
    for (let ix = 0; ix <= w; ix++) {
      const x = ix * sizeX - offX, z = iz * sizeZ - offZ;
      let best = -FLT_MAX;
      for (const [cx, cz] of [[ix - 1, iz - 1], [ix, iz - 1], [ix - 1, iz], [ix, iz]]) {
        if (cx < 0 || cz < 0 || cx >= w || cz >= d) continue;
        const L = lists.get(cz * w + cx);
        if (!L) continue;
        for (const fi of L.A) { const y = faceHeight(V, g.faces[fi], x, z); if (y !== null && y > best) best = y; }
      }
      heights[iz * (w + 1) + ix] = best;
    }
  }
  const map = Buffer.alloc(w * d * 2, 0xFF);
  const cells = [], cellLists = [];
  let hmax = -FLT_MAX, hmin = FLT_MAX;
  for (const h of heights) if (h > -FLT_MAX) { hmax = Math.max(hmax, h); hmin = Math.min(hmin, h); }
  for (let iz = 0; iz < d; iz++) {
    for (let ix = 0; ix < w; ix++) {
      const L = lists.get(iz * w + ix);
      if (!L) continue;
      if (L.A.length > 255 || L.B.length > 255) throw new Error(`part ${index}: cell (${ix}, ${iz}) has more than 255 faces in a list`);
      if (cells.length >= 0xFFFF) throw new Error(`part ${index}: more than 65,534 cells`);
      map.writeUInt16BE(cells.length, (iz * w + ix) * 2);
      const C = Buffer.alloc(0x30);
      const corner = [iz * (w + 1) + ix, iz * (w + 1) + ix + 1, (iz + 1) * (w + 1) + ix, (iz + 1) * (w + 1) + ix + 1];
      const hs = corner.map((k) => heights[k]);
      const hasA = L.A.length > 0;
      C[0] = hs.indexOf(Math.max(...hs));
      C[1] = hs.indexOf(Math.min(...hs));
      C[2] = hasA ? 1 : 0;
      C[3] = hasA ? 4 : 5;
      C.writeUInt32BE(1 | (L.B.length ? 2 : 0) | (!hasA || hs.some((h) => h <= -FLT_MAX) ? 0x14 : 0), 4);
      const ys = hasA ? L.ya : L.yb;
      C.writeFloatBE(Math.max(...ys), 8);
      C.writeFloatBE(Math.min(...ys), 0xC);
      corner.forEach((k, j) => C.writeUInt16BE(k, 0x10 + 2 * j));
      C.writeFloatBE(ix * sizeX - offX, 0x18);
      C.writeFloatBE(iz * sizeZ - offZ, 0x1C);
      C[0x20] = L.A.length;
      C[0x28] = L.B.length;
      cells.push(C);
      const u16s = (a) => { if (!a.length) return null; const b = Buffer.alloc(a.length * 2); a.sort((x, y) => x - y).forEach((v, k) => b.writeUInt16BE(v, 2 * k)); return b; };
      cellLists.push([u16s(L.A), u16s(L.B)]);
    }
  }
  const H = Buffer.alloc(0x110);
  H.writeUInt16BE(V.length, 0);
  const mx = [0, 1, 2].map((k) => Math.max(...V.map((v) => v[k]))), mn = [0, 1, 2].map((k) => Math.min(...V.map((v) => v[k])));
  [...mx, ...mn].forEach((x, k) => H.writeFloatBE(x, 0x10 + 4 * k));
  H.writeUInt16BE(normals.length, 0x28);
  H.writeUInt16BE(g.faces.length, 0x30);
  H.writeUInt16BE(heights.length, 0x38);
  H.writeFloatBE(hmax, 0x40);
  H.writeFloatBE(hmin, 0x44);
  H.writeUInt16BE(cells.length, 0x48);
  H.writeUInt16BE(V.length, 0x78);
  H.writeUInt16BE(w, 0x80);
  H.writeUInt16BE(like ? like.hdr.readUInt16BE(0x82) : (isRoot ? 0 : g.kind || 4), 0x82);
  H.writeFloatBE(offX, 0x8C); H.writeFloatBE(offZ, 0x90); H.writeFloatBE(sizeX, 0x94); H.writeFloatBE(sizeZ, 0x98);
  H.writeUInt32BE(like ? like.hdr.readUInt32BE(0x9C) : (isRoot ? 0x00241FC0 : 0x800), 0x9C);
  H.writeUInt32BE(like ? like.hdr.readUInt32BE(0xA0) : (isRoot ? 0x7C80ACB2 : 0), 0xA0);
  H.writeUInt32BE(g.sub.length, 0xA4);
  H.writeUInt32BE(d, 0x108);
  const vtx = Buffer.alloc(V.length * 12), pv = Buffer.alloc(V.length * 0x1C);
  V.forEach((v, i) => v.forEach((x, k) => { vtx.writeFloatBE(x, i * 12 + 4 * k); pv.writeFloatBE(x, i * 0x1C + 4 * k); pv.writeUInt16BE(0xFFFF, i * 0x1C + 0x10); }));
  const nrm = Buffer.alloc(normals.length * 12);
  normals.forEach((n, i) => n.forEach((x, k) => nrm.writeFloatBE(x, i * 12 + 4 * k)));
  const hgt = Buffer.alloc(heights.length * 4);
  heights.forEach((h, i) => hgt.writeFloatBE(h, i * 4));
  return { hdr: H, vtx, nrm, face, hgt, cell: cells, lists: cellLists, r4c: Buffer.alloc(0),
    nodes: [0, 0, 0, 0, 0, 0].map(() => Buffer.alloc(0)), pv, map, dome: null, sub: [] };
}

// Geometry (+ an optional read like file) -> .hsd bytes. Sub-parts pair with the like file's parts by index.
export function build(G, likeP = null) {
  const likeFlat = likeP ? (() => { const o = []; const walk = (P) => { o.push(P); P.sub.forEach(walk); }; walk(likeP); return o; })() : [];
  let n = 0;
  const make = (g, isRoot) => {
    const index = n++;
    const P = buildPart(g, likeFlat[index] ?? null, isRoot, index);
    P.sub = g.sub.map((s) => make(s, false));
    return P;
  };
  return write(make(G, true));
}

// ---- the tool's ground query (method 4 of GroundTestRecursive 801370C4, over every part) ----

export function query(P, x, z) {
  let best = null;
  const walk = (P) => {
    const { w, d, offX, offZ, sizeX, sizeZ } = gridOf(P);
    const ix = Math.floor((x + offX) / sizeX), iz = Math.floor((z + offZ) / sizeZ);
    if (ix >= 0 && iz >= 0 && ix < w && iz < d) {
      const c = P.map.readUInt16BE((iz * w + ix) * 2);
      if (c !== 0xFFFF) {
        const V = (i) => [0, 4, 8].map((k) => P.vtx.readFloatBE(i * 12 + k));
        for (const list of P.lists[c]) {
          if (!list) continue;
          let hit = null;
          for (let k = 0; k < list.length / 2; k++) {
            const fi = list.readUInt16BE(2 * k), o = fi * 0x38, n = P.face.readUInt32BE(o) & 15;
            const vi = [0, 1, 2, 3].slice(0, n).map((j) => P.face.readUInt16BE(o + 4 + 2 * j));
            const Vs = []; vi.forEach((v) => { Vs[v] = V(v); });
            const y = faceHeight(Vs, { vi }, x, z);
            if (y !== null && (hit === null || y > hit.height)) hit = { height: y, kind: P.face[o + 0xE], material: P.face[o + 0xF] };
          }
          if (hit) { if (best === null || hit.height > best.height) best = hit; break; }
        }
      }
    }
    P.sub.forEach(walk);
  };
  walk(P);
  return best;
}

// The root grid sampled every `step`: [{ x, z, q }].
export function sampleFloor(P, step = 0.25) {
  const { w, d, offX, offZ, sizeX, sizeZ } = gridOf(P);
  const out = [];
  for (let z = -offZ + step / 2; z < d * sizeZ - offZ; z += step) for (let x = -offX + step / 2; x < w * sizeX - offX; x += step) out.push({ x, z, q: query(P, x, z) });
  return out;
}

export function raise(G, dy) {
  return { ...G, verts: G.verts.map(([x, y, z]) => [x, y + dy, z]), sub: G.sub.map((s) => raise(s, dy)) };
}

// Export -> build -> query comparison on stage/arb_a_0.pac, then the same raised by 2.0.
export function selftest(apf = DEFAULT_APF, log = console.log, source = 'vanilla:arb_a') {
  const problems = [];
  const vanilla = read(loadSource(source, apf));
  const obj = toObj(geometry(vanilla), source);
  const parsed = fromObj(obj);
  const rebuilt = read(build(parsed.root, vanilla));
  const raised = read(build(raise(parsed.root, 2.0), vanilla));
  const a = sampleFloor(vanilla), b = sampleFloor(rebuilt), c = sampleFloor(raised);
  let floor = 0, same = 0, up = 0, worst = 0;
  a.forEach((s, i) => {
    const r = b[i].q, u = c[i].q;
    if (s.q === null) { if (r !== null) problems.push(`(${s.x}, ${s.z}): no floor in the vanilla file, ${r.height} in the rebuilt one`); return; }
    floor++;
    const dd = r === null ? Infinity : Math.abs(r.height - s.q.height);
    worst = Math.max(worst, dd);
    if (dd <= 0.001 && r.kind === s.q.kind && r.material === s.q.material) same++;
    else if (problems.length < 20) problems.push(`(${s.x}, ${s.z}): vanilla ${s.q.height} k${s.q.kind} m${s.q.material}, rebuilt ${r ? `${r.height} k${r.kind} m${r.material}` : 'none'}`);
    if (u !== null && Math.abs(u.height - s.q.height - 2.0) <= 0.001) up++;
    else if (problems.length < 20) problems.push(`(${s.x}, ${s.z}): raised ${u ? u.height : 'none'}, vanilla ${s.q.height}`);
  });
  log(`hsdc --selftest ${source}: ${a.length} points, ${floor} over a floor; rebuilt equal ${same} (worst ${worst.toFixed(6)}), raised by 2.0 ${up}`);
  if (floor === 0) problems.push('no sample point over a floor');
  return problems;
}

// ---- command line ----

function main(argv) {
  const opt = (name) => { const i = argv.indexOf(name); if (i < 0) return null; const v = argv[i + 1]; argv.splice(i, 2); return v; };
  const apf = opt('--apf') ?? DEFAULT_APF;
  const like = opt('--like');
  const [cmd, ...rest] = argv;
  if (cmd === '--check') {
    const r = check(apf);
    return r.bad === 0 && r.ok === 47 ? 0 : 1;
  }
  if (cmd === '--selftest') {
    const problems = selftest(apf);
    for (const p of problems) console.log(`  ${p}`);
    console.log(problems.length ? 'hsdc --selftest: FAIL' : 'hsdc --selftest: pass');
    return problems.length ? 1 : 0;
  }
  if (cmd === '--export' && rest.length === 2) {
    fs.writeFileSync(rest[1], toObj(geometry(read(loadSource(rest[0], apf))), rest[0]));
    console.log(`hsdc: ${rest[1]} written from ${rest[0]}`);
    return 0;
  }
  if (cmd === '--build' && rest.length === 2) {
    const { root, like: objLike } = fromObj(fs.readFileSync(rest[0], 'utf8'));
    const likeSource = like ?? objLike;
    const out = build(root, likeSource ? read(loadSource(likeSource, apf)) : null);
    fs.writeFileSync(rest[1], out);
    console.log(`hsdc: ${rest[1]} written (${out.length} bytes${likeSource ? `, like ${likeSource}` : ''})`);
    return 0;
  }
  if (cmd === '--query' && rest.length === 3) {
    const q = query(read(loadSource(rest[0], apf)), Number(rest[1]), Number(rest[2]));
    console.log(q ? `height ${q.height} kind ${q.kind} material ${q.material}` : 'no floor');
    return 0;
  }
  console.error(`usage:\n${USAGE.map((u) => `  ${u}`).join('\n')}`);
  return 2;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  let code;
  try {
    code = main(process.argv.slice(2));
  } catch (error) {
    console.error(`hsdc: ${error.message}`);
    code = 1;
  }
  process.exit(code);
}
