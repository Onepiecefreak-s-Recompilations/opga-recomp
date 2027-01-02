// GX textures, GX TPL files and PNG pictures for the Node tools (P244). A library without dependencies (node:zlib for
// PNG): tools/tpl.mjs is its command line; the runtime's own port is runtime/src/mods/gx_texture.cpp (pack.toml
// op = "pictures"), which encodes the same way. Shared with any tool that writes game textures (a .gmf converter's
// .tpl2 is a TPL too: writeTpl + encodeImage).
//
//   import * as gx from './gxtex.mjs';
//   gx.readPng(buffer)                          -> { width, height, rgba }            (straight alpha, 8 bits a channel)
//   gx.writePng({ width, height, rgba })        -> Buffer (RGBA, 8 bits)
//   gx.parseTpl(buffer)                         -> { images: [{ width, height, format, data, wrapS, wrapT, minFilter,
//                                                  magFilter, lodBias, edgeLod, minLod, maxLod, unpacked,
//                                                  palette: null | { format, count, unpacked, pad, data } }] }
//   gx.writeTpl(tpl)                            -> Buffer (the game's layout, below)
//   gx.decodeImage(image)                       -> { width, height, rgba }
//   gx.encodeImage(picture, format, options)    -> image fields { width, height, format, data, palette }
//   gx.replacePictures(tplBuffer, [{ image, picture, format?, palette?, fit? }]) -> Buffer
//   gx.fit(picture, width, height)              -> picture (area average on premultiplied alpha)
//
// TPL (Dolphin SDK texture palette; vault references/menu-asset-formats ".tpl", references/model-formats ".tpl2"):
// u32 magic 0x0020AF30, u32 count, u32 table offset (0xC); table of {u32 image header, u32 palette header or 0}; image
// header 0x24 bytes: u16 height, u16 width, u32 format, u32 data, u32 wrap s, u32 wrap t, u32 min filter, u32 mag filter,
// f32 LOD bias, u8 edge LOD, u8 min LOD, u8 max LOD, u8 unpacked; palette header 0xC bytes: u16 count, u8 unpacked, u8
// pad, u32 format (0 IA8, 1 RGB565, 2 RGB5A3), u32 data. The game's menu TPLs (char_sel_<c>, eng_<c>_<n>p, sp_<c>,
// cmd_<c>) lay them out as: header, table, the palette headers, the palette data (from a 32-byte boundary), the image
// headers, then the image data (from a 32-byte boundary, each image on one); writeTpl writes that layout, so a parsed
// game file written again is byte-identical (tpl.mjs selftest checks it on the disc's files).
//
// Texel layouts (blocks of 32 bytes in raster order, texels in raster order inside a block): I4 / C4 / CMPR 8 x 8, I8 /
// IA4 / C8 8 x 4, IA8 / RGB565 / RGB5A3 / C14X2 4 x 4, RGBA8 4 x 4 in 64 bytes (16 AR pairs, then 16 GB pairs). 4-bit
// texels: the high nibble is the left one. IA4: high nibble alpha. IA8: byte 0 alpha, byte 1 intensity. CMPR: an 8 x 8
// block holds four DXT1 blocks (top left, top right, bottom left, bottom right), each two big-endian RGB565 colours and
// four bytes of 2-bit indexes (a row a byte, the left texel in the top bits); colour 0 > colour 1 gives 4 colours
// (index 2 = (5 c0 + 3 c1) / 8, index 3 = (3 c0 + 5 c1) / 8), else 3 and a transparent index 3. The decoder is aurora's
// (third_party/aurora/lib/gfx/texture_convert.cpp BuildRGBA8FromCMPR, ExpandTo8), which is what the recompilation draws.
import zlib from 'node:zlib';

export const TPL_MAGIC = 0x0020AF30;
export const FORMAT = { I4: 0, I8: 1, IA4: 2, IA8: 3, RGB565: 4, RGB5A3: 5, RGBA8: 6, C4: 8, C8: 9, C14X2: 10, CMPR: 14 };
export const PALETTE_FORMAT = { IA8: 0, RGB565: 1, RGB5A3: 2 };
export const FORMAT_NAME = Object.fromEntries(Object.entries(FORMAT).map(([k, v]) => [v, k]));
export const PALETTE_NAME = Object.fromEntries(Object.entries(PALETTE_FORMAT).map(([k, v]) => [v, k]));
const BLOCKS = { 0: [8, 8, 4], 1: [8, 4, 8], 2: [8, 4, 8], 3: [4, 4, 16], 4: [4, 4, 16], 5: [4, 4, 16], 6: [4, 4, 32],
  8: [8, 8, 4], 9: [8, 4, 8], 10: [4, 4, 16], 14: [8, 8, 4] };
export const isPaletted = (format) => format === 8 || format === 9 || format === 10;
export const paletteSize = (format) => (format === 8 ? 16 : format === 9 ? 256 : 16384);

// A format name ("c8", "CMPR", "rgb5a3") or number -> number; undefined for an unknown one.
export function formatOf(value) {
  if (typeof value === 'number') return BLOCKS[value] ? value : undefined;
  return FORMAT[String(value).toUpperCase()];
}
export function paletteFormatOf(value) {
  if (typeof value === 'number') return PALETTE_NAME[value] ? value : undefined;
  return PALETTE_FORMAT[String(value).toUpperCase()];
}

// Bytes of one level of a w x h texture (the size padded to whole blocks).
export function textureBytes(format, width, height) {
  const b = BLOCKS[format];
  if (!b) throw new Error(`GX format ${format} is not known`);
  const [bw, bh, bits] = b;
  return (Math.ceil(width / bw) * bw * Math.ceil(height / bh) * bh * bits) / 8;
}
function levelBytes(format, width, height, levels) {
  let n = 0, w = width, h = height;
  for (let i = 0; i < levels; i++) { n += textureBytes(format, w, h); w = Math.max(1, w >> 1); h = Math.max(1, h >> 1); }
  return n;
}

// ---- channel expansion (aurora's ExpandTo8) and the nearest value back ----
export const e3 = (n) => ((n << 5) | (n << 2) | (n >> 1)) & 0xFF;
export const e4 = (n) => n * 17;
export const e5 = (n) => (n << 3) | (n >> 2);
export const e6 = (n) => (n << 2) | (n >> 4);
const makeBack = (bits, expand) => {
  const t = new Uint8Array(256), max = (1 << bits) - 1;
  for (let v = 0; v < 256; v++) {
    let best = 0, bd = 1e9;
    for (let n = 0; n <= max; n++) { const d = Math.abs(expand(n) - v); if (d < bd) { bd = d; best = n; } }
    t[v] = best;
  }
  return t;
};
// The n whose expansion is nearest to v (ties to the lower n), for 3, 4, 5 and 6 bits.
export const q3 = makeBack(3, e3), q4 = makeBack(4, e4), q5 = makeBack(5, e5), q6 = makeBack(6, e6);
export const luminance = (r, g, b) => (77 * r + 150 * g + 29 * b + 128) >> 8;

// ---- 16-bit colours ----
// Opaque colours (3-bit alpha 7) take the RGB555 form unless the A3RGB444 form with alpha 7 is nearer (a colour that
// came from that form comes back as it was).
export function rgb5a3(r, g, b, a) {
  const a3 = q3[a];
  const translucent = (a3 << 12) | (q4[r] << 8) | (q4[g] << 4) | q4[b];
  if (a3 !== 7) return translucent;
  const opaque = 0x8000 | (q5[r] << 10) | (q5[g] << 5) | q5[b];
  const d5 = Math.abs(e5(q5[r]) - r) + Math.abs(e5(q5[g]) - g) + Math.abs(e5(q5[b]) - b) + (255 - a);
  const d4 = Math.abs(e4(q4[r]) - r) + Math.abs(e4(q4[g]) - g) + Math.abs(e4(q4[b]) - b) + Math.abs(e3(7) - a);
  return d4 < d5 ? translucent : opaque;
}
export function fromRgb5a3(v, out, o) {
  if (v & 0x8000) { out[o] = e5((v >> 10) & 31); out[o + 1] = e5((v >> 5) & 31); out[o + 2] = e5(v & 31); out[o + 3] = 255; }
  else { out[o] = e4((v >> 8) & 15); out[o + 1] = e4((v >> 4) & 15); out[o + 2] = e4(v & 15); out[o + 3] = e3((v >> 12) & 7); }
}
export const rgb565 = (r, g, b) => (q5[r] << 11) | (q6[g] << 5) | q5[b];
export function fromRgb565(v, out, o) {
  out[o] = e5((v >> 11) & 31); out[o + 1] = e6((v >> 5) & 63); out[o + 2] = e5(v & 31); out[o + 3] = 255;
}
export const ia8 = (r, g, b, a) => (a << 8) | luminance(r, g, b);
export function fromIa8(v, out, o) { const i = v & 0xFF; out[o] = i; out[o + 1] = i; out[o + 2] = i; out[o + 3] = v >> 8; }
const PALETTE_ENCODE = [ia8, (r, g, b) => rgb565(r, g, b), rgb5a3];
const PALETTE_DECODE = [fromIa8, fromRgb565, fromRgb5a3];

// ---- texel order ----
// Calls fn(i, x, y) for texel i of the stream (padding texels too: x >= w or y >= h).
function forTexels(width, height, bw, bh, fn) {
  let i = 0;
  for (let by = 0; by < height; by += bh) {
    for (let bx = 0; bx < width; bx += bw) {
      for (let y = 0; y < bh; y++) for (let x = 0; x < bw; x++) fn(i++, bx + x, by + y);
    }
  }
}

// ---- decode ----
export function decodeImage(image) {
  const { width: w, height: h, format } = image;
  const data = image.data;
  const rgba = new Uint8Array(w * h * 4);
  const put = (x, y, r, g, b, a) => {
    if (x >= w || y >= h) return;
    const o = (y * w + x) * 4; rgba[o] = r; rgba[o + 1] = g; rgba[o + 2] = b; rgba[o + 3] = a;
  };
  const tmp = new Uint8Array(4);
  const u16 = (i) => (data[i * 2] << 8) | data[i * 2 + 1];
  let palette = null;
  if (isPaletted(format)) {
    if (!image.palette) throw new Error(`format ${FORMAT_NAME[format]} needs a palette`);
    const p = image.palette, dec = PALETTE_DECODE[p.format];
    if (!dec) throw new Error(`palette format ${p.format} is not known`);
    palette = new Uint8Array(p.count * 4);
    for (let k = 0; k < p.count; k++) dec((p.data[k * 2] << 8) | p.data[k * 2 + 1], palette, k * 4);
  }
  const pal = (k, x, y) => {
    if (x >= w || y >= h) return;
    if (k >= palette.length / 4) { put(x, y, 0, 0, 0, 0); return; }
    put(x, y, palette[k * 4], palette[k * 4 + 1], palette[k * 4 + 2], palette[k * 4 + 3]);
  };
  switch (format) {
    case 0: forTexels(w, h, 8, 8, (i, x, y) => { const v = e4((data[i >> 1] >> ((i & 1) ? 0 : 4)) & 15); put(x, y, v, v, v, v); }); break;
    case 1: forTexels(w, h, 8, 4, (i, x, y) => { const v = data[i]; put(x, y, v, v, v, v); }); break;
    case 2: forTexels(w, h, 8, 4, (i, x, y) => { const v = e4(data[i] & 15); put(x, y, v, v, v, e4(data[i] >> 4)); }); break;
    case 3: forTexels(w, h, 4, 4, (i, x, y) => { const v = data[i * 2 + 1]; put(x, y, v, v, v, data[i * 2]); }); break;
    case 4: forTexels(w, h, 4, 4, (i, x, y) => { fromRgb565(u16(i), tmp, 0); put(x, y, ...tmp); }); break;
    case 5: forTexels(w, h, 4, 4, (i, x, y) => { fromRgb5a3(u16(i), tmp, 0); put(x, y, ...tmp); }); break;
    case 6: {
      let block = 0;
      for (let by = 0; by < h; by += 4) for (let bx = 0; bx < w; bx += 4, block++) {
        const o = block * 64;
        for (let t = 0; t < 16; t++) {
          put(bx + (t & 3), by + (t >> 2), data[o + t * 2 + 1], data[o + 32 + t * 2], data[o + 32 + t * 2 + 1], data[o + t * 2]);
        }
      }
      break;
    }
    case 8: forTexels(w, h, 8, 8, (i, x, y) => pal((data[i >> 1] >> ((i & 1) ? 0 : 4)) & 15, x, y)); break;
    case 9: forTexels(w, h, 8, 4, (i, x, y) => pal(data[i], x, y)); break;
    case 10: forTexels(w, h, 4, 4, (i, x, y) => pal(u16(i) & 0x3FFF, x, y)); break;
    case 14: {
      let o = 0;
      const c = new Uint8Array(16);
      for (let by = 0; by < h; by += 8) for (let bx = 0; bx < w; bx += 8) {
        for (let sub = 0; sub < 4; sub++, o += 8) {
          const sx = bx + (sub & 1) * 4, sy = by + (sub >> 1) * 4;
          cmprPalette((data[o] << 8) | data[o + 1], (data[o + 2] << 8) | data[o + 3], c);
          for (let y = 0; y < 4; y++) {
            const bits = data[o + 4 + y];
            for (let x = 0; x < 4; x++) {
              const k = ((bits >> (6 - 2 * x)) & 3) * 4;
              put(sx + x, sy + y, c[k], c[k + 1], c[k + 2], c[k + 3]);
            }
          }
        }
      }
      break;
    }
    default: throw new Error(`GX format ${format} is not known`);
  }
  return { width: w, height: h, rgba };
}

const blend35 = (a, b) => (3 * a + 5 * b) >> 3;  // aurora's S3TCBlend(a, b)
// The four colours (RGBA) of a CMPR sub-block, as aurora decodes them.
export function cmprPalette(c0, c1, out) {
  fromRgb565(c0, out, 0); fromRgb565(c1, out, 4);
  if (c0 > c1) {
    for (let k = 0; k < 3; k++) { out[8 + k] = blend35(out[4 + k], out[k]); out[12 + k] = blend35(out[k], out[4 + k]); }
    out[11] = 255; out[15] = 255;
  } else {
    for (let k = 0; k < 3; k++) { out[8 + k] = (out[k] + out[4 + k]) >> 1; out[12 + k] = out[8 + k]; }
    out[11] = 255; out[15] = 0;
  }
  return out;
}

// ---- encode ----
// picture { width, height, rgba }, format (number or name); options { palette: palette format (default RGB5A3) }.
export function encodeImage(picture, format, options = {}) {
  format = formatOf(format);
  if (format === undefined) throw new Error('unknown GX format');
  const { width: w, height: h, rgba } = picture;
  if (!(w > 0 && h > 0 && w <= 1024 && h <= 1024)) throw new Error(`a GX texture is 1 to 1024 texels a side (this one is ${w} x ${h})`);
  const data = Buffer.alloc(textureBytes(format, w, h));
  const at = (x, y) => (x < w && y < h ? (y * w + x) * 4 : -1);
  const px = (o, k) => (o < 0 ? 0 : rgba[o + k]);
  const lum = (o) => (o < 0 ? 0 : luminance(rgba[o], rgba[o + 1], rgba[o + 2]));
  const put16 = (i, v) => { data[i * 2] = v >> 8; data[i * 2 + 1] = v & 0xFF; };
  let palette = null;
  switch (format) {
    case 0: forTexels(w, h, 8, 8, (i, x, y) => { data[i >> 1] |= q4[lum(at(x, y))] << ((i & 1) ? 0 : 4); }); break;
    case 1: forTexels(w, h, 8, 4, (i, x, y) => { data[i] = lum(at(x, y)); }); break;
    case 2: forTexels(w, h, 8, 4, (i, x, y) => { const o = at(x, y); data[i] = (q4[px(o, 3)] << 4) | q4[lum(o)]; }); break;
    case 3: forTexels(w, h, 4, 4, (i, x, y) => { const o = at(x, y); data[i * 2] = px(o, 3); data[i * 2 + 1] = lum(o); }); break;
    case 4: forTexels(w, h, 4, 4, (i, x, y) => { const o = at(x, y); put16(i, rgb565(px(o, 0), px(o, 1), px(o, 2))); }); break;
    case 5: forTexels(w, h, 4, 4, (i, x, y) => { const o = at(x, y); put16(i, rgb5a3(px(o, 0), px(o, 1), px(o, 2), px(o, 3))); }); break;
    case 6: {
      let block = 0;
      for (let by = 0; by < h; by += 4) for (let bx = 0; bx < w; bx += 4, block++) {
        const b = block * 64;
        for (let t = 0; t < 16; t++) {
          const o = at(bx + (t & 3), by + (t >> 2));
          data[b + t * 2] = px(o, 3); data[b + t * 2 + 1] = px(o, 0); data[b + 32 + t * 2] = px(o, 1); data[b + 32 + t * 2 + 1] = px(o, 2);
        }
      }
      break;
    }
    case 8: case 9: case 10: {
      const pf = options.palette === undefined ? PALETTE_FORMAT.RGB5A3 : paletteFormatOf(options.palette);
      if (pf === undefined) throw new Error('unknown palette format');
      const q = quantize(picture, paletteSize(format), pf);
      if (format === 8) forTexels(w, h, 8, 8, (i, x, y) => { data[i >> 1] |= (x < w && y < h ? q.indices[y * w + x] : 0) << ((i & 1) ? 0 : 4); });
      else if (format === 9) forTexels(w, h, 8, 4, (i, x, y) => { data[i] = x < w && y < h ? q.indices[y * w + x] : 0; });
      else forTexels(w, h, 4, 4, (i, x, y) => put16(i, x < w && y < h ? q.indices[y * w + x] : 0));
      const count = format === 10 ? Math.max(16, (q.palette.length + 15) & ~15) : paletteSize(format);
      const pd = Buffer.alloc(count * 2);
      q.palette.forEach((v, k) => { pd[k * 2] = v >> 8; pd[k * 2 + 1] = v & 0xFF; });
      palette = { format: pf, count, unpacked: 0, pad: 0, data: pd };
      break;
    }
    case 14: {
      let o = 0;
      const block = new Uint8Array(64);
      for (let by = 0; by < h; by += 8) for (let bx = 0; bx < w; bx += 8) {
        for (let sub = 0; sub < 4; sub++, o += 8) {
          const sx = bx + (sub & 1) * 4, sy = by + (sub >> 1) * 4;
          for (let t = 0; t < 16; t++) {
            // Padding texels (past the width or height) repeat the edge, so they do not force the transparent mode.
            const s = at(Math.min(w - 1, sx + (t & 3)), Math.min(h - 1, sy + (t >> 2)));
            for (let k = 0; k < 4; k++) block[t * 4 + k] = rgba[s + k];
          }
          encodeCmprBlock(block, data, o);
        }
      }
      break;
    }
    default: throw new Error(`GX format ${format} is not known`);
  }
  return { width: w, height: h, format, data, palette };
}

// ---- palette quantisation ----
// The pixels as palette colours (exactly when they have no more distinct colours than `count` after conversion to the
// palette format, else median cut and k-means on premultiplied RGBA), and each pixel's index. A picture with fully
// transparent pixels keeps one fully transparent entry.
export function quantize(picture, count, paletteFormat = PALETTE_FORMAT.RGB5A3) {
  const { width: w, height: h, rgba } = picture;
  const enc = PALETTE_ENCODE[paletteFormat], dec = PALETTE_DECODE[paletteFormat];
  const n = w * h;
  const keys = new Uint32Array(n);
  const hist = new Map();
  for (let i = 0; i < n; i++) {
    const o = i * 4;
    const k = enc(rgba[o], rgba[o + 1], rgba[o + 2], rgba[o + 3]);
    keys[i] = k;
    hist.set(k, (hist.get(k) ?? 0) + 1);
  }
  const indices = count > 256 ? new Uint16Array(n) : new Uint8Array(n);
  if (hist.size <= count) {
    // Exact: the entries in order of first use.
    const index = new Map(), palette = [];
    for (let i = 0; i < n; i++) {
      let k = index.get(keys[i]);
      if (k === undefined) { k = palette.length; index.set(keys[i], k); palette.push(keys[i]); }
      indices[i] = k;
    }
    return { palette, indices, exact: true };
  }
  // The distinct colours, premultiplied, with their counts.
  const tmp = new Uint8Array(4);
  const colours = [];
  let transparentKey = -1;
  for (const [k, c] of hist) {
    dec(k, tmp, 0);
    if (tmp[3] === 0) { if (transparentKey < 0 || k === 0) transparentKey = k; continue; }
    const a = tmp[3] / 255;
    colours.push({ key: k, v: [tmp[0] * a, tmp[1] * a, tmp[2] * a, tmp[3]], n: c });
  }
  const slots = count - (transparentKey >= 0 ? 1 : 0);
  let centres = medianCut(colours, slots);
  centres = kmeans(colours, centres, 8);
  // The entries: each centre in the palette format (un-premultiplied), duplicates dropped.
  const palette = [];
  if (transparentKey >= 0) palette.push(transparentKey);
  const seen = new Set(palette);
  for (const c of centres) {
    const a = Math.max(0, Math.min(255, Math.round(c[3])));
    if (a === 0) continue;
    const un = (v) => Math.max(0, Math.min(255, Math.round((v * 255) / a)));
    const k = enc(un(c[0]), un(c[1]), un(c[2]), a);
    if (!seen.has(k)) { seen.add(k); palette.push(k); }
  }
  const pv = palette.map((k) => { dec(k, tmp, 0); const a = tmp[3] / 255; return [tmp[0] * a, tmp[1] * a, tmp[2] * a, tmp[3]]; });
  const nearest = new Map();
  for (const [k] of hist) {
    dec(k, tmp, 0);
    if (tmp[3] === 0 && transparentKey >= 0) { nearest.set(k, 0); continue; }
    const a = tmp[3] / 255, v = [tmp[0] * a, tmp[1] * a, tmp[2] * a, tmp[3]];
    let best = 0, bd = Infinity;
    for (let j = 0; j < pv.length; j++) {
      const p = pv[j], d0 = p[0] - v[0], d1 = p[1] - v[1], d2 = p[2] - v[2], d3 = p[3] - v[3];
      const d = d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3;
      if (d < bd) { bd = d; best = j; }
    }
    nearest.set(k, best);
  }
  for (let i = 0; i < n; i++) indices[i] = nearest.get(keys[i]);
  return { palette, indices, exact: false };
}

function medianCut(colours, count) {
  if (colours.length === 0) return [];
  const boxes = [colours.slice()];
  const stat = (box) => {
    let best = -1, axis = 0;
    for (let k = 0; k < 4; k++) {
      let lo = Infinity, hi = -Infinity;
      for (const c of box) { if (c.v[k] < lo) lo = c.v[k]; if (c.v[k] > hi) hi = c.v[k]; }
      if (hi - lo > best) { best = hi - lo; axis = k; }
    }
    let weight = 0;
    for (const c of box) weight += c.n;
    return { range: best, axis, score: box.length > 1 ? best * Math.sqrt(weight) : -1 };
  };
  const stats = [stat(boxes[0])];
  while (boxes.length < count) {
    let pick = -1, score = 0;
    for (let i = 0; i < boxes.length; i++) if (stats[i].score > score) { score = stats[i].score; pick = i; }
    if (pick < 0) break;
    const box = boxes[pick], axis = stats[pick].axis;
    box.sort((a, b) => a.v[axis] - b.v[axis]);
    let total = 0;
    for (const c of box) total += c.n;
    let run = 0, cut = 1;
    for (let i = 0; i < box.length - 1; i++) { run += box[i].n; if (run * 2 >= total) { cut = i + 1; break; } cut = i + 1; }
    const a = box.slice(0, cut), b = box.slice(cut);
    boxes[pick] = a; stats[pick] = stat(a);
    boxes.push(b); stats.push(stat(b));
  }
  return boxes.map((box) => {
    const s = [0, 0, 0, 0];
    let t = 0;
    for (const c of box) { for (let k = 0; k < 4; k++) s[k] += c.v[k] * c.n; t += c.n; }
    return s.map((v) => v / t);
  });
}

function kmeans(colours, centres, iterations) {
  if (centres.length === 0) return centres;
  const assign = new Int32Array(colours.length);
  for (let it = 0; it < iterations; it++) {
    const sums = centres.map(() => [0, 0, 0, 0, 0]);
    for (let i = 0; i < colours.length; i++) {
      const v = colours[i].v;
      let best = 0, bd = Infinity;
      for (let j = 0; j < centres.length; j++) {
        const p = centres[j], d0 = p[0] - v[0], d1 = p[1] - v[1], d2 = p[2] - v[2], d3 = p[3] - v[3];
        const d = d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3;
        if (d < bd) { bd = d; best = j; }
      }
      assign[i] = best;
      const s = sums[best], c = colours[i].n;
      s[0] += v[0] * c; s[1] += v[1] * c; s[2] += v[2] * c; s[3] += v[3] * c; s[4] += c;
    }
    let moved = false;
    centres = centres.map((p, j) => {
      const s = sums[j];
      if (s[4] === 0) return p;
      const q = [s[0] / s[4], s[1] / s[4], s[2] / s[4], s[3] / s[4]];
      if (Math.abs(q[0] - p[0]) + Math.abs(q[1] - p[1]) + Math.abs(q[2] - p[2]) + Math.abs(q[3] - p[3]) > 0.01) moved = true;
      return q;
    });
    if (!moved) break;
  }
  return centres;
}

// ---- CMPR ----
// One 4 x 4 block (16 RGBA texels; alpha < 128 = transparent) into out[o .. o + 8].
export function encodeCmprBlock(block, out, o) {
  const opaque = [];
  let transparent = false;
  for (let t = 0; t < 16; t++) {
    if (block[t * 4 + 3] < 128) transparent = true;
    else opaque.push(t);
  }
  if (opaque.length === 0) {
    out[o] = 0; out[o + 1] = 0; out[o + 2] = 0; out[o + 3] = 0;
    out[o + 4] = 0xFF; out[o + 5] = 0xFF; out[o + 6] = 0xFF; out[o + 7] = 0xFF;
    return;
  }
  const pts = opaque.map((t) => [block[t * 4], block[t * 4 + 1], block[t * 4 + 2]]);
  const pal = new Uint8Array(16);
  // Error and indexes of the endpoint pair (c0, c1 as u16) in its mode.
  const evaluate = (c0, c1) => {
    cmprPalette(c0, c1, pal);
    const four = c0 > c1;
    const idx = new Uint8Array(16).fill(3);
    let err = 0;
    for (let j = 0; j < opaque.length; j++) {
      const p = pts[j];
      let best = 0, bd = Infinity;
      for (let k = 0; k < (four ? 4 : 3); k++) {
        const d0 = pal[k * 4] - p[0], d1 = pal[k * 4 + 1] - p[1], d2 = pal[k * 4 + 2] - p[2];
        const d = d0 * d0 + d1 * d1 + d2 * d2;
        if (d < bd) { bd = d; best = k; }
      }
      idx[opaque[j]] = best;
      err += bd;
    }
    return { err, idx, c0, c1 };
  };
  // Both orders of a pair: the 4-colour mode (c0 > c1) unless a texel is transparent, and the 3-colour mode (c0 <= c1).
  const tryPair = (a, b, best) => {
    const ka = rgb565(...a.map(clamp8)), kb = rgb565(...b.map(clamp8));
    const hi = Math.max(ka, kb), lo = Math.min(ka, kb);
    const options = [];
    if (!transparent && hi !== lo) options.push([hi, lo]);
    options.push([lo, hi]);
    for (const [c0, c1] of options) {
      const r = evaluate(c0, c1);
      if (!best || r.err < best.err) best = r;
    }
    return best;
  };
  // Least squares endpoints for the indexes of `r` (weights of c0: 1, 0, 5/8, 3/8 or 1, 0, 1/2).
  const refine = (r) => {
    const four = r.c0 > r.c1;
    const wOf = four ? [1, 0, 5 / 8, 3 / 8] : [1, 0, 0.5, -1];
    let aa = 0, ab = 0, bb = 0;
    const ax = [0, 0, 0], bx = [0, 0, 0];
    for (let j = 0; j < opaque.length; j++) {
      const wgt = wOf[r.idx[opaque[j]]];
      if (wgt < 0) continue;
      const u = 1 - wgt;
      aa += wgt * wgt; ab += wgt * u; bb += u * u;
      for (let k = 0; k < 3; k++) { ax[k] += wgt * pts[j][k]; bx[k] += u * pts[j][k]; }
    }
    const det = aa * bb - ab * ab;
    if (Math.abs(det) < 1e-9) return null;
    const e0 = [0, 0, 0], e1 = [0, 0, 0];
    for (let k = 0; k < 3; k++) { e0[k] = (ax[k] * bb - bx[k] * ab) / det; e1[k] = (bx[k] * aa - ax[k] * ab) / det; }
    return [e0, e1];
  };
  // Candidates: the principal axis of the texels, and the box corners.
  const mean = [0, 0, 0];
  for (const p of pts) for (let k = 0; k < 3; k++) mean[k] += p[k] / pts.length;
  const cov = [0, 0, 0, 0, 0, 0];
  for (const p of pts) {
    const d = [p[0] - mean[0], p[1] - mean[1], p[2] - mean[2]];
    cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2]; cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
  }
  let v = [1, 1, 1];
  for (let it = 0; it < 8; it++) {
    const nv = [cov[0] * v[0] + cov[1] * v[1] + cov[2] * v[2], cov[1] * v[0] + cov[3] * v[1] + cov[4] * v[2], cov[2] * v[0] + cov[4] * v[1] + cov[5] * v[2]];
    const len = Math.hypot(...nv);
    if (len < 1e-9) break;
    v = nv.map((x) => x / len);
  }
  let tmin = Infinity, tmax = -Infinity, pmin = pts[0], pmax = pts[0];
  for (const p of pts) {
    const t = (p[0] - mean[0]) * v[0] + (p[1] - mean[1]) * v[1] + (p[2] - mean[2]) * v[2];
    if (t < tmin) { tmin = t; pmin = p; }
    if (t > tmax) { tmax = t; pmax = p; }
  }
  const lo = [255, 255, 255], hi = [0, 0, 0];
  for (const p of pts) for (let k = 0; k < 3; k++) { lo[k] = Math.min(lo[k], p[k]); hi[k] = Math.max(hi[k], p[k]); }
  let best = null;
  best = tryPair(pmin, pmax, best);
  best = tryPair(mean.map((m, k) => m + tmin * v[k]), mean.map((m, k) => m + tmax * v[k]), best);
  best = tryPair(lo, hi, best);
  best = tryPair([lo[0], lo[1], hi[2]], [hi[0], hi[1], lo[2]], best);
  best = tryPair([lo[0], hi[1], lo[2]], [hi[0], lo[1], hi[2]], best);
  best = tryPair([hi[0], lo[1], lo[2]], [lo[0], hi[1], hi[2]], best);
  for (let it = 0; it < 3 && best.err > 0; it++) {
    const e = refine(best);
    if (!e) break;
    const before = best.err;
    best = tryPair(e[0], e[1], best);
    if (best.err >= before) break;
  }
  out[o] = best.c0 >> 8; out[o + 1] = best.c0 & 0xFF; out[o + 2] = best.c1 >> 8; out[o + 3] = best.c1 & 0xFF;
  for (let y = 0; y < 4; y++) {
    out[o + 4 + y] = (best.idx[y * 4] << 6) | (best.idx[y * 4 + 1] << 4) | (best.idx[y * 4 + 2] << 2) | best.idx[y * 4 + 3];
  }
}
const clamp8 = (x) => Math.max(0, Math.min(255, Math.round(x)));

// ---- TPL ----
export function parseTpl(buf) {
  if (buf.length < 12 || buf.readUInt32BE(0) !== TPL_MAGIC) throw new Error('not a GX TPL (magic 0x0020AF30)');
  const count = buf.readUInt32BE(4), table = buf.readUInt32BE(8);
  if (count > 0x10000 || table + count * 8 > buf.length) throw new Error(`the TPL's table (${count} images at 0x${table.toString(16)}) runs past its ${buf.length} bytes`);
  const images = [];
  for (let i = 0; i < count; i++) {
    const ih = buf.readUInt32BE(table + i * 8), ph = buf.readUInt32BE(table + i * 8 + 4);
    if (ih === 0 || ih + 0x24 > buf.length) throw new Error(`image ${i}: header at 0x${ih.toString(16)} is outside the file`);
    const image = {
      height: buf.readUInt16BE(ih), width: buf.readUInt16BE(ih + 2), format: buf.readUInt32BE(ih + 4),
      wrapS: buf.readUInt32BE(ih + 0xC), wrapT: buf.readUInt32BE(ih + 0x10), minFilter: buf.readUInt32BE(ih + 0x14),
      magFilter: buf.readUInt32BE(ih + 0x18), lodBias: buf.readFloatBE(ih + 0x1C), edgeLod: buf[ih + 0x20],
      minLod: buf[ih + 0x21], maxLod: buf[ih + 0x22], unpacked: buf[ih + 0x23], palette: null,
    };
    if (!BLOCKS[image.format]) throw new Error(`image ${i}: GX format ${image.format} is not known`);
    const at = buf.readUInt32BE(ih + 8), size = levelBytes(image.format, image.width, image.height, Math.max(1, image.maxLod + 1));
    if (at + size > buf.length) throw new Error(`image ${i}: ${size} bytes of data at 0x${at.toString(16)} run past the file`);
    image.data = Buffer.from(buf.subarray(at, at + size));
    if (ph !== 0) {
      if (ph + 0xC > buf.length) throw new Error(`image ${i}: palette header at 0x${ph.toString(16)} is outside the file`);
      const pc = buf.readUInt16BE(ph), pd = buf.readUInt32BE(ph + 8);
      if (pd + pc * 2 > buf.length) throw new Error(`image ${i}: palette data run past the file`);
      image.palette = { count: pc, unpacked: buf[ph + 2], pad: buf[ph + 3], format: buf.readUInt32BE(ph + 4), data: Buffer.from(buf.subarray(pd, pd + pc * 2)) };
    } else if (isPaletted(image.format)) {
      throw new Error(`image ${i}: format ${FORMAT_NAME[image.format]} without a palette`);
    }
    images.push(image);
  }
  return { images };
}

const align32 = (x) => (x + 31) & ~31;
export function writeTpl(tpl) {
  const n = tpl.images.length;
  const table = 0xC;
  let at = table + n * 8;
  const palHeader = [], palData = [], imgHeader = [], imgData = [];
  for (let i = 0; i < n; i++) if (tpl.images[i].palette) { palHeader[i] = at; at += 0xC; }
  if (tpl.images.some((im) => im.palette)) at = align32(at);  // the game's files: no gap without palettes
  for (let i = 0; i < n; i++) if (tpl.images[i].palette) { palData[i] = at; at = at + tpl.images[i].palette.data.length; }
  // The game's files have palettes of 16 or 256 entries (32-byte multiples); another count keeps the next 32-aligned.
  for (let i = 0; i < n; i++) { imgHeader[i] = at; at += 0x24; }
  at = align32(at);
  for (let i = 0; i < n; i++) { imgData[i] = at; at = align32(at + tpl.images[i].data.length); }
  const out = Buffer.alloc(at);
  out.writeUInt32BE(TPL_MAGIC, 0); out.writeUInt32BE(n, 4); out.writeUInt32BE(table, 8);
  for (let i = 0; i < n; i++) {
    const im = tpl.images[i];
    out.writeUInt32BE(imgHeader[i], table + i * 8);
    out.writeUInt32BE(im.palette ? palHeader[i] : 0, table + i * 8 + 4);
    const h = imgHeader[i];
    out.writeUInt16BE(im.height, h); out.writeUInt16BE(im.width, h + 2); out.writeUInt32BE(im.format, h + 4);
    out.writeUInt32BE(imgData[i], h + 8); out.writeUInt32BE(im.wrapS ?? 0, h + 0xC); out.writeUInt32BE(im.wrapT ?? 0, h + 0x10);
    out.writeUInt32BE(im.minFilter ?? 1, h + 0x14); out.writeUInt32BE(im.magFilter ?? 1, h + 0x18);
    out.writeFloatBE(im.lodBias ?? 0, h + 0x1C);
    out[h + 0x20] = im.edgeLod ?? 0; out[h + 0x21] = im.minLod ?? 0; out[h + 0x22] = im.maxLod ?? 0; out[h + 0x23] = im.unpacked ?? 0;
    Buffer.from(im.data).copy(out, imgData[i]);
    if (im.palette) {
      const p = palHeader[i];
      out.writeUInt16BE(im.palette.count, p); out[p + 2] = im.palette.unpacked ?? 0; out[p + 3] = im.palette.pad ?? 0;
      out.writeUInt32BE(im.palette.format, p + 4); out.writeUInt32BE(palData[i], p + 8);
      Buffer.from(im.palette.data).copy(out, palData[i]);
    }
  }
  return out;
}

// The TPL with images re-encoded from pictures. Each edit: { image (index; the count appends one), picture, format?
// (default the image's own, for an appended image C8), palette? (default the image's own palette format, else RGB5A3),
// fit? (true: fitted to the image's size; [w, h]: to that size) }. The header fields (wrap, filter, LOD bias) stay the
// image's (an appended image copies the last image's; its palette is RGB5A3 unless given).
export function replacePictures(buf, edits) {
  const tpl = parseTpl(buf);
  for (const e of edits) {
    if (!(Number.isInteger(e.image) && e.image >= 0 && e.image <= tpl.images.length)) {
      throw new Error(`image ${e.image}: the TPL has ${tpl.images.length} images (the next index appends one)`);
    }
    const old = tpl.images[e.image] ?? tpl.images[tpl.images.length - 1] ?? {};
    const format = e.format !== undefined ? formatOf(e.format) : e.image < tpl.images.length ? old.format : FORMAT.C8;
    if (format === undefined) throw new Error(`image ${e.image}: unknown format ${e.format}`);
    const paletteFormat = e.palette !== undefined ? paletteFormatOf(e.palette)
      : e.image < tpl.images.length && old.palette ? old.palette.format : PALETTE_FORMAT.RGB5A3;
    let picture = e.picture;
    if (e.fit === true) picture = fit(picture, old.width ?? picture.width, old.height ?? picture.height);
    else if (Array.isArray(e.fit)) picture = fit(picture, e.fit[0], e.fit[1]);
    const enc = encodeImage(picture, format, { palette: paletteFormat });
    tpl.images[e.image] = { ...old, ...enc, minLod: 0, maxLod: 0 };
  }
  return writeTpl(tpl);
}

// ---- pictures ----
// Area average of the premultiplied pixels (straight alpha out).
export function fit(picture, width, height) {
  const { width: sw, height: sh, rgba } = picture;
  if (sw === width && sh === height) return picture;
  const out = new Uint8Array(width * height * 4);
  for (let y = 0; y < height; y++) {
    const y0 = (y * sh) / height, y1 = ((y + 1) * sh) / height;
    for (let x = 0; x < width; x++) {
      const x0 = (x * sw) / width, x1 = ((x + 1) * sw) / width;
      let r = 0, g = 0, b = 0, a = 0, t = 0;
      for (let sy = Math.floor(y0); sy < Math.min(sh, Math.ceil(y1)); sy++) {
        const wy = Math.min(y1, sy + 1) - Math.max(y0, sy);
        for (let sx = Math.floor(x0); sx < Math.min(sw, Math.ceil(x1)); sx++) {
          const wgt = wy * (Math.min(x1, sx + 1) - Math.max(x0, sx));
          const o = (sy * sw + sx) * 4, al = rgba[o + 3];
          r += rgba[o] * al * wgt; g += rgba[o + 1] * al * wgt; b += rgba[o + 2] * al * wgt; a += al * wgt; t += wgt;
        }
      }
      const o = (y * width + x) * 4;
      if (a > 0) { out[o] = clamp8(r / a); out[o + 1] = clamp8(g / a); out[o + 2] = clamp8(b / a); }
      out[o + 3] = clamp8(a / t);
    }
  }
  return { width, height, rgba: out };
}

// ---- PNG ----
const PNG_SIGNATURE = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
export function readPng(buf) {
  if (buf.length < 8 || !buf.subarray(0, 8).equals(PNG_SIGNATURE)) throw new Error('not a PNG');
  let p = 8, ihdr = null, plte = null, trns = null;
  const idat = [];
  while (p + 8 <= buf.length) {
    const len = buf.readUInt32BE(p), type = buf.toString('latin1', p + 4, p + 8), data = buf.subarray(p + 8, p + 8 + len);
    if (p + 12 + len > buf.length) throw new Error(`PNG chunk ${type} runs past the file`);
    if (type === 'IHDR') ihdr = data;
    else if (type === 'PLTE') plte = data;
    else if (type === 'tRNS') trns = data;
    else if (type === 'IDAT') idat.push(data);
    else if (type === 'IEND') break;
    p += 12 + len;
  }
  if (!ihdr || ihdr.length < 13) throw new Error('PNG without IHDR');
  const width = ihdr.readUInt32BE(0), height = ihdr.readUInt32BE(4), depth = ihdr[8], type = ihdr[9];
  if (ihdr[10] !== 0 || ihdr[11] !== 0) throw new Error('PNG: unknown compression or filter method');
  if (ihdr[12] !== 0) throw new Error('PNG: interlaced (Adam7) pictures are not read; save it without interlacing');
  const channels = { 0: 1, 2: 3, 3: 1, 4: 2, 6: 4 }[type];
  if (!channels || ![1, 2, 4, 8, 16].includes(depth) || (type !== 0 && type !== 3 && depth < 8) || (type === 3 && depth > 8)) {
    throw new Error(`PNG: colour type ${type} with bit depth ${depth} is not valid`);
  }
  if (!(width > 0 && height > 0 && width <= 16384 && height <= 16384)) throw new Error(`PNG: size ${width} x ${height}`);
  const bpp = Math.max(1, (channels * depth) >> 3), stride = Math.ceil((width * channels * depth) / 8);
  const raw = zlib.inflateSync(Buffer.concat(idat));
  if (raw.length < height * (stride + 1)) throw new Error('PNG: the image data are short');
  const px = Buffer.alloc(height * stride);
  for (let y = 0; y < height; y++) {
    const f = raw[y * (stride + 1)], src = y * (stride + 1) + 1, dst = y * stride;
    for (let x = 0; x < stride; x++) {
      const a = x >= bpp ? px[dst + x - bpp] : 0, b = y ? px[dst - stride + x] : 0, c = y && x >= bpp ? px[dst - stride + x - bpp] : 0;
      let v = raw[src + x];
      if (f === 1) v += a;
      else if (f === 2) v += b;
      else if (f === 3) v += (a + b) >> 1;
      else if (f === 4) { const pp = a + b - c, pa = Math.abs(pp - a), pb = Math.abs(pp - b), pc = Math.abs(pp - c); v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
      else if (f !== 0) throw new Error(`PNG: filter ${f}`);
      px[dst + x] = v & 0xFF;
    }
  }
  const rgba = new Uint8Array(width * height * 4);
  const sample = (y, i) => {  // sample i of row y, scaled to 8 bits (palette indexes as they are)
    if (depth === 8) return px[y * stride + i];
    if (depth === 16) return px[y * stride + i * 2];
    const bit = i * depth, v = (px[y * stride + (bit >> 3)] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
    return type === 3 ? v : Math.round((v * 255) / ((1 << depth) - 1));
  };
  const sample16 = (y, i) => (depth === 16 ? px.readUInt16BE(y * stride + i * 2) : -1);
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const o = (y * width + x) * 4;
      if (type === 3) {
        const k = sample(y, x);
        if (!plte || k * 3 + 2 >= plte.length) throw new Error('PNG: a palette index past the palette');
        rgba[o] = plte[k * 3]; rgba[o + 1] = plte[k * 3 + 1]; rgba[o + 2] = plte[k * 3 + 2]; rgba[o + 3] = trns && k < trns.length ? trns[k] : 255;
      } else if (type === 0 || type === 4) {
        const v = sample(y, x * channels);
        rgba[o] = v; rgba[o + 1] = v; rgba[o + 2] = v;
        rgba[o + 3] = type === 4 ? sample(y, x * 2 + 1) : 255;
        if (type === 0 && trns && trns.length >= 2) {
          const key = trns.readUInt16BE(0), raw16 = depth === 16 ? sample16(y, x) : depth === 8 ? v : Math.round((v * ((1 << depth) - 1)) / 255);
          if (raw16 === key) rgba[o + 3] = 0;
        }
      } else {
        for (let k = 0; k < 3; k++) rgba[o + k] = sample(y, x * channels + k);
        rgba[o + 3] = type === 6 ? sample(y, x * 4 + 3) : 255;
        if (type === 2 && trns && trns.length >= 6) {
          const same = [0, 1, 2].every((k) => (depth === 16 ? sample16(y, x * 3 + k) : sample(y, x * 3 + k)) === trns.readUInt16BE(k * 2));
          if (same) rgba[o + 3] = 0;
        }
      }
    }
  }
  return { width, height, rgba };
}

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; }
  return t;
})();
const crc32 = (buf) => { let c = 0xFFFFFFFF; for (const b of buf) c = CRC_TABLE[(c ^ b) & 0xFF] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };
export function writePng({ width, height, rgba }) {
  const chunk = (type, data) => {
    const head = Buffer.alloc(8); head.writeUInt32BE(data.length, 0); head.write(type, 4, 'latin1');
    const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(Buffer.concat([head.subarray(4), data])), 0);
    return Buffer.concat([head, data, crc]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0); ihdr.writeUInt32BE(height, 4); ihdr[8] = 8; ihdr[9] = 6;
  const raw = Buffer.alloc(height * (width * 4 + 1));
  for (let y = 0; y < height; y++) Buffer.from(rgba.buffer, rgba.byteOffset + y * width * 4, width * 4).copy(raw, y * (width * 4 + 1) + 1);
  return Buffer.concat([PNG_SIGNATURE, chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
}

// ---- comparison ----
// { mean, max, differing } over the RGBA channels of two pictures of one size; `transparentAlike` counts two texels
// with alpha 0 as equal whatever their colours (they draw the same).
export function compare(a, b, transparentAlike = true) {
  if (a.width !== b.width || a.height !== b.height) throw new Error('the pictures differ in size');
  let sum = 0, max = 0, differing = 0;
  for (let i = 0; i < a.width * a.height; i++) {
    const o = i * 4;
    if (transparentAlike && a.rgba[o + 3] === 0 && b.rgba[o + 3] === 0) continue;
    let any = false;
    for (let k = 0; k < 4; k++) {
      const d = Math.abs(a.rgba[o + k] - b.rgba[o + k]);
      sum += d; if (d > max) max = d; if (d) any = true;
    }
    if (any) differing++;
  }
  return { mean: sum / (a.width * a.height * 4), max, differing };
}
