#!/usr/bin/env node
// objreg: stage setup file (`<stage>.obj_reg`, pack entry type 0x2E) and stage object-type file (`<stage>.obj_typ`,
// type 0x2B) reader, writer and TOML form.
//   node tools/objreg.mjs --check [<pack>...] [--apf <oga2.apf>]
//   node tools/objreg.mjs --dump <source> [--apf <oga2.apf>]
//   node tools/objreg.mjs --typ <source> [--apf <oga2.apf>]
//   node tools/objreg.mjs --to-toml <source> <out.toml> [--apf <oga2.apf>]
//   node tools/objreg.mjs --from-toml <in.toml> <out.obj_reg | out.obj_typ>
//   node tools/objreg.mjs --selftest [--apf <oga2.apf>]
//
// <source> is a .obj_reg / .obj_typ file, a .pac file with a `#obj_reg` / `#obj_typ` suffix (its entry of that kind),
// or `vanilla:<pack stem>.obj_reg` / `.obj_typ` (`vanilla:brt_a.obj_reg` = that entry of stage/brt_a_0.pac in oga2.apf).
// --apf defaults to data/extract/files/oga2.apf. <pack> for --check is an archive path (`stage/brt_a_0.pac`) or a stem
// (`brt_a`); without one every stage pack of oga2.apf that holds the files.
//
// A Node port of programs/ModResearch/r4a/objreg.py (docs/mod-system-phase5.md H10, step 6); the layout is the vault's
// references/stage-setup-files. It is an offline modder tool: a mod ships the entry it writes (a pack edit
// `op = "replace"`, `file = ...`); the runtime never runs it.
//
// The writer is canonical: it lays the tail out as the vanilla files do (every +0x24 block in record order, then every
// +0x28 camera-hit block in record order, then the +0x2C names (older packs only), then the effect node names in record
// and effect order, 0x20 bytes a slot), so a parsed file written again is byte-identical, and a record added, removed
// or edited gets fresh offsets.
//
// --check      reads, writes back and compares every .obj_reg / .obj_typ of the stage packs (128 files in the 64 packs
//              that hold them; entries by name, the later one of two equal names winning, as extract.py writes them),
//              and the same through the TOML form (file -> TOML -> file). Exit 1 on any difference.
// --dump/--typ print the header fields and records of a .obj_reg / the type records of a .obj_typ (objreg.py's).
// --to-toml    writes the TOML form; --from-toml writes the file back from it (the kind from [obj_reg] / [obj_typ]).
// --selftest   the unit checks: brt_a's files with an added type record (a copy of 0x101 as 0xF80) and an added object
//              record (a copy of a 0x101 record, type 0xF80, flag 0x80000, a camera-hit block and a 34-byte node name)
//              written, parsed and written again, and through the TOML form, byte for byte; the offsets of the moved
//              tail; a TOML record built with `from` and named fields.
//
// TOML form. [obj_reg] `header` is the 0x780-byte header with the count +0x770 zeroed (the writer sets it), as `raw`
// lines. Each [[record]] has the named fields below and `raw`, the whole 0x588-byte record with the tail offsets
// (+0x24, +0x28, +0x2C, effect +0x28) zeroed; a named field, when present, is written over `raw`. A record may give
// `from = <n>` instead of (or before) `raw`: the raw bytes, blocks and names of record n (an earlier record of the same
// file). Its tail blocks are `block24` (raw lines) with `block24_size`, `camera` (raw lines, 0x34 bytes), `hook` (the
// +0x2C name) and `node_names` ({ "<effect index>" = "<name>" }, effects whose anchor mode +0x0E is 2, 4 or 5).
//   record fields: type (+0x00), flags (+0x04), nth (u8 +0x72), variant (s32 +0x94), model_slot (+0x9C),
//   category_entry (u16 +0x6C), category_init (u16 +0x6E), effects (u8 +0x92), cues (u8 +0x93),
//   position / rotation / scale (3 floats each at +0xA0 / +0xAC / +0xB8)
// [obj_typ] has [[type]] rows: id (+0x08), category (+0x0C), flags ([+0x10, +0x14]), models (the model keys: count
// +0x18 = its length, keys at +0x1C; at most 8), motion (s32 +0x3C), motion2 (s32 +0x40), variant (s32 +0x68), `raw`
// (0xD0 bytes) and `from`, as for records.
// `raw` lines are `<offset>: <hex bytes>` (16 bytes a line, spaces ignored); a line left out is zero.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { apfListing, pacEntries, entryData } from './fsm.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const DEFAULT_APF = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');

const USAGE = [
  'node tools/objreg.mjs --check [<pack>...] [--apf <oga2.apf>]',
  'node tools/objreg.mjs --dump <source> [--apf <oga2.apf>]',
  'node tools/objreg.mjs --typ <source> [--apf <oga2.apf>]',
  'node tools/objreg.mjs --to-toml <source> <out.toml> [--apf <oga2.apf>]',
  'node tools/objreg.mjs --from-toml <in.toml> <out.obj_reg | out.obj_typ>',
  'node tools/objreg.mjs --selftest [--apf <oga2.apf>]',
];

export const REC0 = 0x780, RECSZ = 0x588;           // object records (Stage::RelocateObjectRecords 8005FC14)
export const EFF0 = 0x128, EFFSZ = 0x5C, NEFF = 8;  // effect records inside a record (StageObjEffect::LoadRecordTable 800ECC00)
export const SE0 = 0x408, SESZ = 0x30, NSE = 8;     // sound cues inside a record (StageObjSe::AddCues 801174E4)
export const CAMSZ = 0x34;                          // camera-hit block behind record +0x28 (StageObj::CreateCameraHit 800C7680)
export const NAMESZ = 0x20;                         // effect node-name slot
const RELOC_EFF_KINDS = new Set([2, 4, 5]);         // effect anchor modes whose +0x28 is a file offset (8005FC14)
export const TYPSZ = 0xD0;
export const COUNT = 0x770;
// New gimmick types (docs/mod-system-phase5.md RQ7): no stage pack, built-in / common / shared row or tested constant
// uses 0xF80-0xFFF, and ids below 0x1000 take the stage banks in RebaseResourceIndices 8012629C (cmplwi 801262B8).
export const NEW_TYPE_FIRST = 0xF80, NEW_TYPE_LAST = 0xFFF;

const u32 = (d, o) => d.readUInt32BE(o);
const f32 = (d, o) => d.readFloatBE(o);
const u16 = (d, o) => d.readUInt16BE(o);
const s32 = (d, o) => d.readInt32BE(o);
const put32 = (d, o, v) => d.writeUInt32BE(v >>> 0, o);
const hex = (v, w = 0) => `0x${(v >>> 0).toString(16).toUpperCase().padStart(w, '0')}`;

export class FormatError extends Error {}
const assert = (ok, why) => { if (!ok) throw new FormatError(why); };

// ---- .obj_reg ----

// -> { header: Buffer 0x780 with +0x770 zeroed, records: [{ raw, spd, cam, hook, names: Map(effect -> Buffer) }] }
export function parseReg(d) {
  const n = u32(d, COUNT);
  const end = REC0 + n * RECSZ;
  assert(d.length >= end, 'file shorter than its records');
  const targets = [];   // { off, i, kind, k }
  const recs = [];
  for (let i = 0; i < n; i++) {
    const b = REC0 + i * RECSZ;
    const raw = Buffer.from(d.subarray(b, b + RECSZ));
    const r = { raw, spd: null, cam: null, hook: null, names: new Map() };
    assert(u32(raw, 0x20) === 0, `record ${i} +0x20 is not 0 (no file uses it)`);
    if (u32(raw, 0x2C)) targets.push({ off: u32(raw, 0x2C), i, kind: 'hook', k: null });
    if (u32(raw, 0x24)) targets.push({ off: u32(raw, 0x24), i, kind: 'spd', k: null });
    if (u32(raw, 0x28)) targets.push({ off: u32(raw, 0x28), i, kind: 'cam', k: null });
    for (let k = 0; k < NEFF; k++) {
      const e = EFF0 + k * EFFSZ;
      if (RELOC_EFF_KINDS.has(raw[e + 0xE]) && u32(raw, e + 0x28)) targets.push({ off: u32(raw, e + 0x28), i, kind: 'name', k });
    }
    recs.push(r);
  }
  const order = { spd: 0, cam: 1, hook: 2, name: 3 };
  const canon = [...targets].sort((a, b) => order[a.kind] - order[b.kind] || a.i - b.i || (a.k ?? -1) - (b.k ?? -1));
  const sortedOffs = targets.map((t) => t.off).sort((a, b) => a - b);
  assert(canon.every((t, j) => t.off === sortedOffs[j]), 'tail blocks are not in the canonical order');
  let pos = end;
  for (let j = 0; j < canon.length; j++) {
    const { off, i, kind, k } = canon[j];
    assert(off === pos, `gap or overlap before 0x${off.toString(16)} (expected 0x${pos.toString(16)})`);
    const nxt = j + 1 < canon.length ? canon[j + 1].off : d.length;
    const r = recs[i];
    if (kind === 'spd') {
      r.spd = Buffer.from(d.subarray(off, nxt)); pos = nxt;
    } else if (kind === 'cam') {
      r.cam = Buffer.from(d.subarray(off, off + CAMSZ)); pos = off + CAMSZ;
    } else {
      const s = d.subarray(off, nxt);
      const z = s.indexOf(0);
      const name = Buffer.from(z < 0 ? s : s.subarray(0, z));
      const slot = (Math.floor(name.length / NAMESZ) + 1) * NAMESZ;
      const want = Buffer.concat([name, Buffer.alloc(slot - name.length)]);
      assert(s.length >= slot && s.subarray(0, slot).equals(want), `name slot of record ${i} effect ${k}`);
      if (kind === 'hook') r.hook = name;
      else r.names.set(k, name);
      pos = off + slot;
    }
  }
  assert(pos === d.length, `trailing bytes after the tail: 0x${pos.toString(16)} of 0x${d.length.toString(16)}`);
  for (const r of recs) {   // offsets are derived data; the writer recomputes them
    for (const o of [0x24, 0x28, 0x2C]) put32(r.raw, o, 0);
    for (const k of r.names.keys()) put32(r.raw, EFF0 + k * EFFSZ + 0x28, 0);
  }
  const header = Buffer.from(d.subarray(0, REC0));
  put32(header, COUNT, 0);
  return { header, records: recs };
}

const nameSlot = (name) => Buffer.concat([name, Buffer.alloc((Math.floor(name.length / NAMESZ) + 1) * NAMESZ - name.length)]);

export function writeReg(m) {
  const recs = m.records;
  const head = Buffer.from(m.header);
  put32(head, COUNT, recs.length);
  const body = recs.map((r) => Buffer.from(r.raw));
  let pos = REC0 + recs.length * RECSZ;
  const tail = [];
  recs.forEach((r, i) => {
    if (r.spd != null) { put32(body[i], 0x24, pos); tail.push(r.spd); pos += r.spd.length; }
  });
  recs.forEach((r, i) => {
    if (r.cam != null) {
      assert(r.cam.length === CAMSZ, `record ${i}: a camera-hit block is 0x34 bytes`);
      put32(body[i], 0x28, pos); tail.push(r.cam); pos += CAMSZ;
    }
  });
  recs.forEach((r, i) => {
    if (r.hook != null) { const s = nameSlot(r.hook); put32(body[i], 0x2C, pos); tail.push(s); pos += s.length; }
  });
  recs.forEach((r, i) => {
    for (const k of [...r.names.keys()].sort((a, b) => a - b)) {
      const s = nameSlot(r.names.get(k));
      assert(RELOC_EFF_KINDS.has(body[i][EFF0 + k * EFFSZ + 0xE]), `record ${i} effect ${k}: a node name needs anchor mode 2, 4 or 5`);
      put32(body[i], EFF0 + k * EFFSZ + 0x28, pos);
      tail.push(s); pos += s.length;
    }
  });
  return Buffer.concat([head, ...body, ...tail]);
}

// ---- .obj_typ ----

export function parseTyp(d) {
  const n = u32(d, 0);
  assert(d.subarray(4, 16).equals(Buffer.alloc(12)) && d.length === 16 + n * TYPSZ, 'obj_typ size or header');
  const out = [];
  for (let i = 0; i < n; i++) out.push(Buffer.from(d.subarray(16 + i * TYPSZ, 16 + (i + 1) * TYPSZ)));
  return out;
}

export function writeTyp(recs) {
  const head = Buffer.alloc(16);
  put32(head, 0, recs.length);
  return Buffer.concat([head, ...recs]);
}

// ---- TOML form ----

const FLOAT_FIELDS = [['position', 0xA0], ['rotation', 0xAC], ['scale', 0xB8]];
// [name, offset, width, signed]
const REC_FIELDS = [['type', 0x00, 4, false], ['flags', 0x04, 4, false], ['nth', 0x72, 1, false], ['variant', 0x94, 4, true],
  ['model_slot', 0x9C, 4, false], ['category_entry', 0x6C, 2, false], ['category_init', 0x6E, 2, false],
  ['effects', 0x92, 1, false], ['cues', 0x93, 1, false]];
const TYP_FIELDS = [['id', 0x08, 4, false], ['category', 0x0C, 4, false], ['motion', 0x3C, 4, true], ['motion2', 0x40, 4, true],
  ['variant', 0x68, 4, true]];

function readField(d, o, w, signed) {
  if (w === 1) return d[o];
  if (w === 2) return u16(d, o);
  return signed ? s32(d, o) : u32(d, o);
}
function writeField(d, o, w, v, name) {
  assert(Number.isInteger(v), `${name} must be an integer`);
  if (w === 1) { assert(v >= 0 && v <= 0xFF, `${name} out of range`); d[o] = v; return; }
  if (w === 2) { assert(v >= 0 && v <= 0xFFFF, `${name} out of range`); d.writeUInt16BE(v, o); return; }
  assert(v >= -0x80000000 && v <= 0xFFFFFFFF, `${name} out of range`);
  put32(d, o, v);
}
const intText = (v, signed) => (signed && v < 0 ? String(v) : hex(v));
function floatText(v) {
  if (Number.isNaN(v)) return 'nan';
  if (v === Infinity) return 'inf';
  if (v === -Infinity) return '-inf';
  if (Object.is(v, -0)) return '-0.0';
  const s = String(v);
  return /[.e]/.test(s) ? s : `${s}.0`;
}

// Raw lines: `<offset>: <hex>` per 16 bytes, zero lines left out.
function rawText(buf) {
  const lines = [];
  const w = buf.length > 0xFFF ? 5 : 3;
  for (let o = 0; o < buf.length; o += 16) {
    const s = buf.subarray(o, Math.min(o + 16, buf.length));
    if (s.every((b) => b === 0)) continue;
    const words = [];
    for (let k = 0; k < s.length; k += 4) words.push(s.subarray(k, k + 4).toString('hex').toUpperCase());
    lines.push(`${o.toString(16).toUpperCase().padStart(w, '0')}: ${words.join(' ')}`);
  }
  return `"""\n${lines.join('\n')}${lines.length ? '\n' : ''}"""`;
}
function rawParse(text, size, what) {
  assert(typeof text === 'string', `${what}: raw lines are a string`);
  const out = Buffer.alloc(size);
  for (const line of text.split(/\r?\n/)) {
    const t = line.trim();
    if (!t) continue;
    const m = /^([0-9A-Fa-f]+)\s*:\s*([0-9A-Fa-f\s]*)$/.exec(t);
    assert(m, `${what}: a raw line is "<offset>: <hex bytes>", not "${t}"`);
    const off = parseInt(m[1], 16);
    const bytes = m[2].replace(/\s+/g, '');
    assert(bytes.length % 2 === 0, `${what}: odd hex digits at ${m[1]}`);
    assert(off + bytes.length / 2 <= size, `${what}: raw line ${m[1]} runs past 0x${size.toString(16)} bytes`);
    Buffer.from(bytes, 'hex').copy(out, off);
  }
  return out;
}
const tomlString = (s) => JSON.stringify(s);
const latin = (b) => b.toString('latin1');

export function regToToml(m, shown = '') {
  const o = [`# objreg: ${shown || 'an .obj_reg'} (tools/objreg.mjs --from-toml writes it back). Layout: vault references/stage-setup-files.`,
    '[obj_reg]', `header = ${rawText(m.header)}`, ''];
  m.records.forEach((r, i) => {
    o.push(`[[record]]   # ${i}`);
    for (const [name, off, w, signed] of REC_FIELDS) o.push(`${name} = ${intText(readField(r.raw, off, w, signed), signed)}`);
    for (const [name, off] of FLOAT_FIELDS) o.push(`${name} = [${[0, 4, 8].map((k) => floatText(f32(r.raw, off + k))).join(', ')}]`);
    o.push(`raw = ${rawText(r.raw)}`);
    if (r.spd != null) o.push(`block24_size = ${hex(r.spd.length)}`, `block24 = ${rawText(r.spd)}`);
    if (r.cam != null) o.push(`camera = ${rawText(r.cam)}`);
    if (r.hook != null) o.push(`hook = ${tomlString(latin(r.hook))}`);
    if (r.names.size) o.push(`node_names = { ${[...r.names.keys()].sort((a, b) => a - b).map((k) => `"${k}" = ${tomlString(latin(r.names.get(k)))}`).join(', ')} }`);
    o.push('');
  });
  return o.join('\n');
}

export function typToToml(recs, shown = '') {
  const o = [`# objreg: ${shown || 'an .obj_typ'} (tools/objreg.mjs --from-toml writes it back). Layout: vault references/stage-setup-files.`,
    '[obj_typ]', ''];
  recs.forEach((r, i) => {
    o.push(`[[type]]   # ${i}`);
    for (const [name, off, w, signed] of TYP_FIELDS) o.push(`${name} = ${intText(readField(r, off, w, signed), signed)}`);
    o.push(`flags = [${hex(u32(r, 0x10))}, ${hex(u32(r, 0x14))}]`);
    const n = u32(r, 0x18);
    if (n <= 8) o.push(`models = [${Array.from({ length: n }, (_, k) => String(s32(r, 0x1C + 4 * k))).join(', ')}]`);
    o.push(`raw = ${rawText(r)}`, '');
  });
  return o.join('\n');
}

function applyFloats(raw, t, where) {
  for (const [name, off] of FLOAT_FIELDS) {
    if (!(name in t)) continue;
    const v = t[name];
    assert(Array.isArray(v) && v.length === 3 && v.every((x) => typeof x === 'number'), `${where}: ${name} is an array of 3 numbers`);
    v.forEach((x, k) => {
      if (Number.isNaN(x) && Number.isNaN(f32(raw, off + 4 * k))) return;   // keep the raw NaN's bits
      raw.writeFloatBE(x, off + 4 * k);
    });
  }
}
const KNOWN_REC = new Set(['from', 'raw', 'block24', 'block24_size', 'camera', 'hook', 'node_names', ...REC_FIELDS.map((f) => f[0]), ...FLOAT_FIELDS.map((f) => f[0])]);
const KNOWN_TYP = new Set(['from', 'raw', 'flags', 'models', ...TYP_FIELDS.map((f) => f[0])]);
const copyRecord = (b) => ({ raw: Buffer.from(b.raw), spd: b.spd && Buffer.from(b.spd), cam: b.cam && Buffer.from(b.cam),
  hook: b.hook && Buffer.from(b.hook), names: new Map(b.names) });

export function regFromToml(doc) {
  const src = doc.obj_reg;
  assert(src && typeof src.header === 'string', '[obj_reg] needs header');
  const header = rawParse(src.header, REC0, 'header');
  put32(header, COUNT, 0);
  const records = [];
  (doc.record ?? []).forEach((t, i) => {
    const where = `record ${i}`;
    for (const k of Object.keys(t)) assert(KNOWN_REC.has(k), `${where}: unknown key ${k}`);
    let r = { raw: Buffer.alloc(RECSZ), spd: null, cam: null, hook: null, names: new Map() };
    if ('from' in t) {
      assert(Number.isInteger(t.from) && t.from >= 0 && t.from < i, `${where}: from must name an earlier record`);
      r = copyRecord(records[t.from]);
    }
    if ('raw' in t) r.raw = rawParse(t.raw, RECSZ, where);
    for (const [name, off, w] of REC_FIELDS) if (name in t) writeField(r.raw, off, w, t[name], `${where}: ${name}`);
    applyFloats(r.raw, t, where);
    if ('block24' in t) {
      assert(Number.isInteger(t.block24_size) && t.block24_size > 0, `${where}: block24 needs block24_size`);
      r.spd = rawParse(t.block24, t.block24_size, `${where} block24`);
    }
    if ('camera' in t) r.cam = rawParse(t.camera, CAMSZ, `${where} camera`);
    if ('hook' in t) { assert(typeof t.hook === 'string', `${where}: hook is a string`); r.hook = Buffer.from(t.hook, 'latin1'); }
    if ('node_names' in t) {
      assert(t.node_names && typeof t.node_names === 'object' && !Array.isArray(t.node_names), `${where}: node_names is a table`);
      r.names = new Map();
      for (const [k, v] of Object.entries(t.node_names)) {
        const e = Number(k);
        assert(Number.isInteger(e) && e >= 0 && e < NEFF && typeof v === 'string', `${where}: node_names keys are effect indexes 0-7, values strings`);
        r.names.set(e, Buffer.from(v, 'latin1'));
      }
    }
    for (const o of [0x24, 0x28, 0x2C]) put32(r.raw, o, 0);
    for (const k of r.names.keys()) put32(r.raw, EFF0 + k * EFFSZ + 0x28, 0);
    records.push(r);
  });
  return { header, records };
}

export function typFromToml(doc) {
  const out = [];
  (doc.type ?? []).forEach((t, i) => {
    const where = `type ${i}`;
    for (const k of Object.keys(t)) assert(KNOWN_TYP.has(k), `${where}: unknown key ${k}`);
    let raw = Buffer.alloc(TYPSZ);
    if ('from' in t) {
      assert(Number.isInteger(t.from) && t.from >= 0 && t.from < i, `${where}: from must name an earlier type`);
      raw = Buffer.from(out[t.from]);
    }
    if ('raw' in t) raw = rawParse(t.raw, TYPSZ, where);
    for (const [name, off, w] of TYP_FIELDS) if (name in t) writeField(raw, off, w, t[name], `${where}: ${name}`);
    if ('flags' in t) {
      assert(Array.isArray(t.flags) && t.flags.length === 2, `${where}: flags is [+0x10, +0x14]`);
      writeField(raw, 0x10, 4, t.flags[0], `${where}: flags`);
      writeField(raw, 0x14, 4, t.flags[1], `${where}: flags`);
    }
    if ('models' in t) {
      assert(Array.isArray(t.models) && t.models.length <= 8, `${where}: models holds at most 8 keys`);
      put32(raw, 0x18, t.models.length);
      t.models.forEach((v, k) => writeField(raw, 0x1C + 4 * k, 4, v, `${where}: models`));
    }
    out.push(raw);
  });
  return out;
}

// The TOML text -> { kind: 'obj_reg' | 'obj_typ', data: Buffer }.
export function fromToml(text) {
  const doc = parseToml(text);
  if (doc.obj_reg) return { kind: 'obj_reg', data: writeReg(regFromToml(doc)) };
  if (doc.obj_typ) return { kind: 'obj_typ', data: writeTyp(typFromToml(doc)) };
  throw new FormatError('the TOML has no [obj_reg] or [obj_typ] table');
}
export const toToml = (kind, data, shown = '') => (kind === 'obj_reg' ? regToToml(parseReg(data), shown) : typToToml(parseTyp(data), shown));

// ---- a small TOML reader: tables, arrays of tables, strings (basic, literal, multi-line), integers (decimal, hex,
// octal, binary, underscores), floats (inf, nan), booleans, arrays and inline tables; no dotted keys or dates. ----

export function parseToml(text) {
  const src = text.replace(/^\uFEFF/, '');
  let p = 0, line = 1;
  const root = {};
  let cur = root;
  const fail = (why) => { throw new FormatError(`TOML line ${line}: ${why}`); };
  const peek = (s) => src.startsWith(s, p);
  const adv = () => { if (src[p] === '\n') line++; p++; };
  const ws = () => { while (p < src.length && (src[p] === ' ' || src[p] === '\t')) p++; };
  const comment = () => { if (src[p] === '#') while (p < src.length && src[p] !== '\n') p++; };
  const wsnl = () => { for (;;) { ws(); comment(); if (src[p] === '\n' || src[p] === '\r') adv(); else break; } };
  const eol = () => {
    ws(); comment();
    if (p >= src.length) return;
    if (src[p] === '\r') p++;
    if (src[p] !== '\n') fail('expected the end of the line');
    adv();
  };
  function key() {
    ws();
    if (src[p] === '"' || src[p] === "'") return string();
    const m = /^[A-Za-z0-9_-]+/.exec(src.slice(p, p + 256));
    if (!m) fail('expected a key');
    p += m[0].length;
    ws();
    if (src[p] === '.') fail('dotted keys are not supported');
    return m[0];
  }
  function escape() {
    const c = src[p + 1];
    const map = { b: '\b', t: '\t', n: '\n', f: '\f', r: '\r', '"': '"', '\\': '\\' };
    if (c in map) { p += 2; return map[c]; }
    if (c === 'u' || c === 'U') {
      const n = c === 'u' ? 4 : 8;
      const h = src.slice(p + 2, p + 2 + n);
      if (h.length !== n || !/^[0-9A-Fa-f]+$/.test(h)) fail('bad \\u escape');
      p += 2 + n;
      return String.fromCodePoint(parseInt(h, 16));
    }
    fail(`bad escape \\${c}`);
  }
  function string() {
    if (peek('"""') || peek("'''")) {
      const q = src.slice(p, p + 3), basic = q === '"""';
      p += 3;
      if (src[p] === '\r') p++;
      if (src[p] === '\n') adv();
      let s = '';
      for (;;) {
        if (p >= src.length) fail('unterminated multi-line string');
        if (peek(q)) { p += 3; return s; }
        if (basic && src[p] === '\\') {
          if (/^\\[ \t]*\r?\n/.test(src.slice(p, p + 64))) { p++; while (/[ \t\r\n]/.test(src[p])) adv(); continue; }
          s += escape();
          continue;
        }
        s += src[p];
        adv();
      }
    }
    const q = src[p];
    p++;
    let s = '';
    for (;;) {
      if (p >= src.length || src[p] === '\n') fail('unterminated string');
      if (src[p] === q) { p++; return s; }
      if (q === '"' && src[p] === '\\') { s += escape(); continue; }
      s += src[p++];
    }
  }
  function value() {
    ws();
    const c = src[p];
    if (c === '"' || c === "'") return string();
    if (c === '[') {
      adv();
      const arr = [];
      for (;;) {
        wsnl();
        if (src[p] === ']') { adv(); return arr; }
        arr.push(value());
        wsnl();
        if (src[p] === ',') { adv(); continue; }
        if (src[p] === ']') { adv(); return arr; }
        fail('expected , or ] in an array');
      }
    }
    if (c === '{') {
      adv();
      const t = {};
      ws();
      if (src[p] === '}') { adv(); return t; }
      for (;;) {
        const k = key();
        ws();
        if (src[p] !== '=') fail('expected = in an inline table');
        adv();
        if (k in t) fail(`duplicate key ${k}`);
        t[k] = value();
        ws();
        if (src[p] === ',') { adv(); continue; }
        if (src[p] === '}') { adv(); return t; }
        fail('expected , or } in an inline table');
      }
    }
    const m = /^[^\s,\]}#]+/.exec(src.slice(p, p + 128));
    if (!m) fail('expected a value');
    const t = m[0];
    p += t.length;
    if (t === 'true') return true;
    if (t === 'false') return false;
    const u = t.replace(/_/g, '');
    if (/^[+-]?(inf|nan)$/.test(u)) return u.endsWith('nan') ? NaN : (u[0] === '-' ? -Infinity : Infinity);
    if (/^0x[0-9A-Fa-f]+$/.test(u)) return parseInt(u.slice(2), 16);
    if (/^0o[0-7]+$/.test(u)) return parseInt(u.slice(2), 8);
    if (/^0b[01]+$/.test(u)) return parseInt(u.slice(2), 2);
    if (/^[+-]?\d+(\.\d+)?([eE][+-]?\d+)?$/.test(u)) return Number(u);
    fail(`bad value ${t}`);
  }
  for (;;) {
    wsnl();
    if (p >= src.length) break;
    if (peek('[[')) {
      p += 2;
      const k = key();
      ws();
      if (!peek(']]')) fail('expected ]]');
      p += 2;
      if (!(k in root)) root[k] = [];
      if (!Array.isArray(root[k])) fail(`${k} is not an array of tables`);
      cur = {};
      root[k].push(cur);
      eol();
      continue;
    }
    if (src[p] === '[') {
      p++;
      const k = key();
      ws();
      if (src[p] !== ']') fail('expected ]');
      p++;
      if (k in root) fail(`table ${k} defined twice`);
      cur = root[k] = {};
      eol();
      continue;
    }
    const k = key();
    ws();
    if (src[p] !== '=') fail('expected =');
    p++;
    if (k in cur) fail(`duplicate key ${k}`);
    cur[k] = value();
    eol();
  }
  return root;
}

// ---- sources ----

// Every stage pack of oga2.apf with its .obj_reg / .obj_typ entries: [{ pack, name, kind, data }] (entries by name, the
// later one of two equal names winning, as extract.py writes them).
export function stageSetupFiles(apf = DEFAULT_APF, only = null) {
  const listing = apfListing(apf);
  const fd = fs.openSync(apf, 'r');
  const out = [];
  try {
    for (const f of listing) {
      if (!f.path.startsWith('stage/') || !f.path.endsWith('.pac')) continue;
      if (only && !only.has(f.path)) continue;
      const d = Buffer.alloc(f.size);
      fs.readSync(fd, d, 0, f.size, f.offset);
      const byName = new Map();
      for (const e of pacEntries(d)) if (e.name.endsWith('.obj_reg') || e.name.endsWith('.obj_typ')) byName.set(e.name, e);
      for (const e of [...byName.values()].sort((a, b) => (a.name < b.name ? -1 : a.name > b.name ? 1 : 0))) {
        out.push({ pack: f.path, name: e.name, kind: e.name.endsWith('.obj_reg') ? 'obj_reg' : 'obj_typ', data: entryData(d, e) });
      }
    }
  } finally {
    fs.closeSync(fd);
  }
  return out;
}

function packEntry(d, kind, shown) {
  const e = pacEntries(d).filter((x) => x.name.endsWith(`.${kind}`)).pop();
  if (!e) throw new Error(`${shown} has no .${kind} entry`);
  return entryData(d, e);
}

// <source> -> { kind, data }.
export function loadSource(source, apf = DEFAULT_APF) {
  const hash = source.lastIndexOf('#');
  if (hash > 0 && /^obj_(reg|typ)$/.test(source.slice(hash + 1))) {
    const kind = source.slice(hash + 1), file = source.slice(0, hash);
    return { kind, data: packEntry(fs.readFileSync(file), kind, file) };
  }
  if (fs.existsSync(source) && fs.statSync(source).isFile()) {
    const kind = source.toLowerCase().endsWith('.obj_typ') ? 'obj_typ' : 'obj_reg';
    return { kind, data: fs.readFileSync(source) };
  }
  const m = /^vanilla:([A-Za-z0-9_]+)\.(obj_reg|obj_typ)$/.exec(source);
  if (!m) throw new Error(`${source}: no such file (a source is a file, <pack>.pac#obj_reg | #obj_typ or vanilla:<stem>.obj_reg | .obj_typ)`);
  const inner = `stage/${m[1].toLowerCase()}_0.pac`;
  const f = apfListing(apf).find((x) => x.path === inner);
  if (!f) throw new Error(`${source}: no ${inner} in ${apf}`);
  const fd = fs.openSync(apf, 'r');
  const d = Buffer.alloc(f.size);
  fs.readSync(fd, d, 0, f.size, f.offset);
  fs.closeSync(fd);
  return { kind: m[2], data: packEntry(d, m[2], `${apf}:${inner}`) };
}

// ---- --check ----

const firstDiff = (a, b) => { let i = 0; while (i < Math.min(a.length, b.length) && a[i] === b[i]) i++; return i; };

export function check(apf = DEFAULT_APF, log = console.log, packs = null) {
  const only = packs && packs.length ? new Set(packs.map((p) => (p.includes('/') ? p.toLowerCase() : `stage/${p.toLowerCase()}_0.pac`))) : null;
  let ok = 0, bad = 0, tomlOk = 0, tomlBad = 0;
  const packSet = new Set();
  const types = new Set();
  for (const { pack, name, kind, data } of stageSetupFiles(apf, only)) {
    packSet.add(pack);
    let w, t;
    try {
      w = kind === 'obj_reg' ? writeReg(parseReg(data)) : writeTyp(parseTyp(data));
      if (kind === 'obj_typ') for (const r of parseTyp(data)) types.add(u32(r, 8));
    } catch (e) {
      if (!(e instanceof FormatError)) throw e;
      bad++; log(`FAIL ${pack}:${name} ${e.message}`); continue;
    }
    if (w.equals(data)) ok++;
    else { bad++; log(`DIFF ${pack}:${name} ${data.length} ${w.length} first at 0x${firstDiff(w, data).toString(16)}`); }
    try {
      t = fromToml(toToml(kind, data, `${pack}:${name}`)).data;
    } catch (e) {
      if (!(e instanceof FormatError)) throw e;
      tomlBad++; log(`TOML FAIL ${pack}:${name} ${e.message}`); continue;
    }
    if (t.equals(data)) tomlOk++;
    else { tomlBad++; log(`TOML DIFF ${pack}:${name} first at 0x${firstDiff(t, data).toString(16)}`); }
  }
  const stage = [...types].filter((x) => x < 0x1000);
  const inNew = [...types].filter((x) => x >= NEW_TYPE_FIRST && x <= NEW_TYPE_LAST);
  log(`objreg --check: ${packSet.size} pack(s), identical ${ok}, different ${bad}; through TOML identical ${tomlOk}, different ${tomlBad}; ` +
    `${types.size} type id(s), highest stage id ${stage.length ? hex(Math.max(...stage)) : '-'}, ${inNew.length} in ${hex(NEW_TYPE_FIRST)}-${hex(NEW_TYPE_LAST)}`);
  return { packs: packSet.size, ok, bad, tomlOk, tomlBad, types: types.size, inNewRange: inNew.length };
}

// ---- building blocks for a mod's files (the game case stage-gimmick-new, --selftest) ----

// Appends a copy of the first type row of `baseType` with id `newType`. -> the new .obj_typ bytes.
export function addType(typData, baseType, newType) {
  const recs = parseTyp(typData);
  const base = recs.find((r) => u32(r, 8) === baseType);
  assert(base, `no type row ${hex(baseType)}`);
  assert(!recs.some((r) => u32(r, 8) === newType), `type ${hex(newType)} is already in the file`);
  const row = Buffer.from(base);
  put32(row, 8, newType);
  return writeTyp([...recs, row]);
}

// Appends a copy of record `from` (an index, or { type }: the first record of that type) with `edit(raw, record)`
// applied. -> { data, index, base }.
export function addRecord(regData, from, edit = () => {}) {
  const m = parseReg(regData);
  const i = typeof from === 'number' ? from : m.records.findIndex((r) => u32(r.raw, 0) === from.type);
  assert(i >= 0 && i < m.records.length, `no base record ${JSON.stringify(from)}`);
  const r = copyRecord(m.records[i]);
  edit(r.raw, r);
  m.records.push(r);
  return { data: writeReg(m), index: m.records.length - 1, base: i };
}

// ---- --selftest ----

export function selftest(apf = DEFAULT_APF, log = console.log) {
  const p = [];
  const reg = loadSource('vanilla:brt_a.obj_reg', apf).data, typ = loadSource('vanilla:brt_a.obj_typ', apf).data;
  const NEW = NEW_TYPE_FIRST;
  const LONG = 'a_node_name_longer_than_32_bytes_x';   // 34 characters: two slots
  const typ2 = addType(typ, 0x101, NEW);
  const rows = parseTyp(typ2), rows0 = parseTyp(typ);
  if (rows.length !== rows0.length + 1 || u32(rows.at(-1), 8) !== NEW) p.push('the added type row is not the last row with id 0xF80');
  const baseRow = rows0.find((r) => u32(r, 8) === 0x101);
  if (!rows.at(-1).subarray(0x0C).equals(baseRow.subarray(0x0C))) p.push('the added type row is not type 0x101 past its id');
  if (!writeTyp(parseTyp(typ2)).equals(typ2)) p.push('the .obj_typ with an added type does not round trip');
  if (!fromToml(toToml('obj_typ', typ2)).data.equals(typ2)) p.push('the .obj_typ with an added type does not round trip through TOML');
  const m0 = parseReg(reg);
  const { data: reg2, index, base } = addRecord(reg, { type: 0x101 }, (raw, r) => {
    put32(raw, 0, NEW);
    put32(raw, 4, u32(raw, 4) | 0x80000);
    r.cam = Buffer.alloc(CAMSZ); r.cam[0x28] = 10;   // shape 10: no volume
    raw[EFF0 + 0xE] = 2;                             // effect 0 anchored on a node
    r.names.set(0, Buffer.from(LONG, 'latin1'));
  });
  const m2 = parseReg(reg2);
  if (m2.records.length !== m0.records.length + 1 || index !== m0.records.length) p.push('the added record is not the last one');
  if (u32(reg2, COUNT) !== m0.records.length + 1) p.push('the count +0x770 is not one more');
  if (!writeReg(m2).equals(reg2)) p.push('the .obj_reg with an added record does not round trip');
  if (!fromToml(toToml('obj_reg', reg2)).data.equals(reg2)) p.push('the .obj_reg with an added record does not round trip through TOML');
  // The tail moved: every vanilla block by one record (0x588), the names also by the added camera-hit block (0x34).
  const at = (i) => REC0 + i * RECSZ;
  const added = at(index);
  const camOff = u32(reg2, added + 0x28), nameOff = u32(reg2, added + EFF0 + 0x28);
  if (!reg2.subarray(camOff, camOff + CAMSZ).equals(m2.records[index].cam)) p.push('the added camera-hit block is not at its offset');
  if (reg2.toString('latin1', nameOff, reg2.indexOf(0, nameOff)) !== LONG || nameOff + 2 * NAMESZ !== reg2.length) p.push('the added node name is not the last block, two slots long');
  let moved = 0;
  for (let i = 0; i < m0.records.length; i++) {
    const shift = (o, by) => { const a = u32(reg, at(i) + o), b = u32(reg2, at(i) + o); if (a && b !== a + by) p.push(`record ${i} +0x${o.toString(16)}: 0x${a.toString(16)} -> 0x${b.toString(16)}`); else if (a) moved++; };
    shift(0x24, RECSZ);
    shift(0x28, RECSZ);
    for (let k = 0; k < NEFF; k++) if (RELOC_EFF_KINDS.has(reg[at(i) + EFF0 + k * EFFSZ + 0xE])) shift(EFF0 + k * EFFSZ + 0x28, RECSZ + CAMSZ);
  }
  if (u32(reg2, added) !== NEW || !(u32(reg2, added + 4) & 0x80000)) p.push('the added record lost its type or flag');
  // Only the edited bytes differ from the base record.
  const rawB = m2.records[base].raw, rawN = m2.records[index].raw;
  const allowed = new Set([0, 1, 2, 3, 4, 5, 6, 7, EFF0 + 0xE]);
  const odd = [];
  for (let o = 0; o < RECSZ; o++) if (rawB[o] !== rawN[o] && !allowed.has(o)) odd.push(hex(o));
  if (odd.length) p.push(`the added record differs from its base at ${odd.join(' ')}`);
  // A TOML record built with from = n and named fields.
  const text = `${toToml('obj_reg', reg)}\n[[record]]\nfrom = ${base}\ntype = ${hex(NEW)}\nflags = ${hex(u32(m0.records[base].raw, 4) | 0x80000)}\nposition = [1.5, 0.0, -2.25]\n`;
  const last = parseReg(fromToml(text).data).records.at(-1).raw;
  if (u32(last, 0) !== NEW || f32(last, 0xA0) !== 1.5 || f32(last, 0xA8) !== -2.25 || !last.subarray(0xAC).equals(m0.records[base].raw.subarray(0xAC))) {
    p.push('a TOML record with from = n and named fields is not the base record with those fields');
  }
  log(`objreg --selftest: brt_a .obj_typ ${typ.length} -> ${typ2.length} bytes (type ${hex(NEW)} from 0x101), .obj_reg ${reg.length} -> ${reg2.length} bytes ` +
    `(record ${index} from record ${base}, ${moved} tail offsets moved), ${p.length} problem(s)`);
  return p;
}

// ---- dumps (objreg.py's --dump / --typ) ----

function dump(data, log = console.log) {
  const m = parseReg(data), h = data;
  const w8 = (v) => v.toString(16).padStart(8, '0');
  log(`word0 ${w8(u32(h, 0))} word1 ${w8(u32(h, 4))}  drop points ${u32(h, 0x18)} (+0x18), +0x10 ${u32(h, 0x10)}`);
  log(`table word ${w8(u32(h, 0x120))} water ${f32(h, 0x128).toFixed(3)} lower ${f32(h, 0x12C).toFixed(3)} ring-out ${f32(h, 0x130).toFixed(3)} camera ${f32(h, 0x134).toFixed(3)}`);
  log(`return points ${u16(h, 0x13C)} water return points ${u16(h, 0x13E)} +0x140 ${u16(h, 0x140)} appear entries ${u16(h, 0x142)}`);
  m.records.forEach((r, i) => {
    const raw = r.raw;
    log(`rec ${String(i).padStart(2)} type ${u32(raw, 0).toString(16).padStart(4)} flags ${w8(u32(raw, 4))} cat-init ${u16(raw, 0x6E).toString(16)} ` +
      `pos (${f32(raw, 0xA0).toFixed(2)} ${f32(raw, 0xA4).toFixed(2)} ${f32(raw, 0xA8).toFixed(2)}) eff ${raw[0x92]} se ${raw[0x93]}` +
      (r.spd ? ` +24 block 0x${r.spd.length.toString(16)}` : '') + (r.cam ? ` cam shape ${r.cam[0x28]}` : '') +
      (r.names.size ? ` names ${JSON.stringify(Object.fromEntries([...r.names].map(([k, v]) => [k, latin(v)])))}` : ''));
  });
}

function typ(data, log = console.log) {
  parseTyp(data).forEach((r, i) => {
    const n = u32(r, 0x18);
    log(`${String(i).padStart(3)} id ${u32(r, 8).toString(16).padStart(4)} cat ${u32(r, 0xC)} flags ${u32(r, 0x10).toString(16).padStart(8, '0')} ${u32(r, 0x14).toString(16).padStart(8, '0')} ` +
      `models ${n} [${Array.from({ length: Math.min(n, 8) }, (_, k) => s32(r, 0x1C + 4 * k)).join(', ')}] motion ${s32(r, 0x3C)} var ${s32(r, 0x68)}`);
  });
}

// ---- command line ----

function main(argv) {
  const opt = (name) => { const i = argv.indexOf(name); if (i < 0) return null; const v = argv[i + 1]; argv.splice(i, 2); return v; };
  const apf = opt('--apf') ?? DEFAULT_APF;
  const [cmd, ...rest] = argv;
  if (cmd === '--check') {
    const r = check(apf, console.log, rest);
    return r.bad === 0 && r.tomlBad === 0 && r.ok > 0 ? 0 : 1;
  }
  if (cmd === '--selftest') {
    const problems = selftest(apf);
    for (const q of problems) console.log(`  ${q}`);
    console.log(problems.length ? 'objreg --selftest: FAIL' : 'objreg --selftest: pass');
    return problems.length ? 1 : 0;
  }
  if ((cmd === '--dump' || cmd === '--typ') && rest.length === 1) {
    const { kind, data } = loadSource(rest[0], apf);
    if ((cmd === '--dump') !== (kind === 'obj_reg')) throw new Error(`${rest[0]} is an .${kind}`);
    (cmd === '--dump' ? dump : typ)(data);
    return 0;
  }
  if (cmd === '--to-toml' && rest.length === 2) {
    const { kind, data } = loadSource(rest[0], apf);
    fs.writeFileSync(rest[1], toToml(kind, data, rest[0]));
    console.log(`objreg: ${rest[1]} written from ${rest[0]} (.${kind})`);
    return 0;
  }
  if (cmd === '--from-toml' && rest.length === 2) {
    const { kind, data } = fromToml(fs.readFileSync(rest[0], 'utf8'));
    fs.writeFileSync(rest[1], data);
    console.log(`objreg: ${rest[1]} written (.${kind}, ${data.length} bytes)`);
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
    console.error(`objreg: ${error.message}`);
    code = 1;
  }
  process.exit(code);
}
