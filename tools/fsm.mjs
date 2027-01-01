// FSM_v1.2 archives of OPGA, read side: the outer oga2.apf and the nested .pac packs (vault references/fsm). A port of
// programs/ApfTools/fsm.py and pac.py for the Node tools (tools/hsdc.mjs); it only reads.
//
//   import { apfListing, readApfFile, pacEntries, entryData } from './fsm.mjs';
//   apfListing(apfPath)            -> [{ path, offset, size }] (paths lower case, '/' separated)
//   readApfFile(apfPath, path)     -> Buffer of that file, or null
//   pacEntries(buffer)             -> [{ name, dir, keys, pos, flags, size, type, method }]
//   entryData(buffer, entry)       -> Buffer: the unpacked entry (chunk methods 0 stored, 3 LZ, 7 zlib)
import fs from 'node:fs';
import zlib from 'node:zlib';

// Method 3: LZ with an 8 KiB window; bit words of 16 bits in the chunk's endianness (vault references/fsm "Method 3").
function lz3(d, big) {
  const o = [];
  for (let i = 0; i < 0x2000; i++) o.push(0);
  let p = 0;
  const rd = () => { const v = big ? (d[p] << 8) | d[p + 1] : d[p] | (d[p + 1] << 8); p += 2; return v; };
  let b = rd(), c = 16;
  const bit = () => { const r = b & 1; b >>= 1; c -= 1; if (c === 0) { b = rd(); c = 16; } return r; };
  for (;;) {
    if (bit()) { o.push(d[p++]); continue; }
    let off, ln;
    if (bit()) {
      const lo = d[p], h = d[p + 1]; p += 2;
      off = -(lo + ((h & 0xF8) << 5)); ln = (h & 7) + 2;
      if ((h & 7) === 0) {
        const x = d[p++];
        if (x === 0) break;
        if (x === 1) continue;
        ln = x + 1;
      }
    } else {
      ln = bit() * 2; ln += bit(); ln += 2;
      off = -d[p++];
    }
    for (let k = 0; k < ln; k++) o.push(o[o.length + off]);
  }
  return Buffer.from(o.slice(0x2000));
}

// One chunk at `p`: u8 endian, u8 method, u32 unpacked, u32 packed, payload from +0x20.
export function chunk(d, p) {
  const big = d[p] !== 0, m = d[p + 1];
  const u = big ? d.readUInt32BE(p + 4) : d.readUInt32LE(p + 4);
  const body = d.subarray(p + 0x20);
  if (m === 0) return { data: Buffer.from(body.subarray(0, u)), method: m, size: u };
  if (m === 3) return { data: lz3(body, big), method: m, size: u };
  if (m === 7) return { data: zlib.inflateSync(body, { finishFlush: zlib.constants.Z_SYNC_FLUSH }), method: m, size: u };
  throw new Error(`chunk method ${m} is not supported`);
}

function table(d) {
  const big = d[0] !== 0;
  const u16 = (o) => (big ? d.readUInt16BE(o) : d.readUInt16LE(o));
  const u32 = (o) => (big ? d.readUInt32BE(o) : d.readUInt32LE(o));
  if (d.toString('latin1', 8, 16) !== 'FSM_v1.2') throw new Error('not an FSM_v1.2 archive');
  const al = u16(2), idw = u32(4);
  const n = u32(16), dirs = u32(20), ts = u32(24), keys = u32(28);
  const start = (0x1F + al) & -al;
  return { big, al, idw, n, dirs, ts, keys, start };
}

const readers = (buf, big) => ({
  u16: (o) => (big ? buf.readUInt16BE(o) : buf.readUInt16LE(o)),
  u32: (o) => (big ? buf.readUInt32BE(o) : buf.readUInt32LE(o)),
});
const cstr = (buf, s) => buf.toString('latin1', s, buf.indexOf(0, s));

// The files of oga2.apf as { path, offset, size } (a directory node's word a is the index after its subtree).
export function apfListing(apfPath) {
  const fd = fs.openSync(apfPath, 'r');
  const d = Buffer.alloc(0x20000);
  fs.readSync(fd, d, 0, d.length, 0);
  fs.closeSync(fd);
  const T = table(d);
  const t = chunk(d, T.start).data;
  const r = readers(t, T.big);
  const ow = T.idw ? 4 : 2, w = ((T.n + T.dirs) * ow + 3) & ~3, data = T.start + ((T.ts + T.al - 1) & -T.al);
  const node = (i) => {
    const q = (T.idw ? r.u32(i * ow) : r.u16(i * ow)) + w + i * 12;
    return { fl: r.u32(q), a: r.u32(q + 4), b: r.u32(q + 8), name: cstr(t, q + 12).toLowerCase() };
  };
  const out = [];
  const range = (i, end, pre) => {
    while (i < end) {
      const e = node(i);
      if (e.fl & 0x10000000) {
        const stop = e.a || end;
        range(i + 1, stop, e.name ? `${pre}${e.name}/` : pre);
        i = stop;
      } else {
        out.push({ path: pre + e.name, offset: data + e.a * T.al, size: e.b });
        i += 1;
      }
    }
  };
  range(0, T.n + T.dirs, '');
  return out;
}

export function readApfFile(apfPath, want, listing = apfListing(apfPath)) {
  const e = listing.find((x) => x.path === want.toLowerCase());
  if (!e) return null;
  const fd = fs.openSync(apfPath, 'r');
  const b = Buffer.alloc(e.size);
  fs.readSync(fd, b, 0, e.size, e.offset);
  fs.closeSync(fd);
  return b;
}

// The entries of a nested .pac (its key words sit between each file node and its name).
export function pacEntries(d) {
  const T = table(d);
  const t = chunk(d, T.start).data;
  const r = readers(t, T.big);
  const ow = T.idw ? 4 : 2, w = ((T.n + T.dirs) * ow + 3) & ~3, data = T.start + ((T.ts + T.al - 1) & -T.al);
  const out = [];
  let ki = 0, pre = '';
  for (let i = 0; i < T.n + T.dirs; i++) {
    const off = T.idw ? r.u32(i * ow) : r.u16(i * ow);
    const q = off + w + i * 12 + ki * 4;
    const fl = r.u32(q), a = r.u32(q + 4), b = r.u32(q + 8);
    let s = q + 12;
    if (fl & 0x10000000) { pre = `${cstr(t, s)}/`; continue; }
    const keys = [];
    for (let k = 0; k < T.keys; k++) keys.push(r.u32(s + 4 * k));
    s += 4 * T.keys; ki += T.keys;
    const pos = data + a * T.al;
    out.push({ name: cstr(t, s).toLowerCase(), dir: pre, keys, pos, flags: fl, size: b,
      type: keys.length > 1 ? keys[1] & 0xFFFF : null, method: d[pos + 1] });
  }
  return out;
}

export const entryData = (d, e) => chunk(d, e.pos).data;
