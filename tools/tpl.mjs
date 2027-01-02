#!/usr/bin/env node
// tpl: GX TPL pictures for mods (P244). PNG -> TPL and back, offline; the runtime encodes a mod's PNGs itself when a
// pack.toml row says op = "pictures" (runtime/include/mods/gx_texture.h, docs/mod-system-phase6.md "P244").
//
//   node tools/tpl.mjs info <source> [--apf <oga2.apf>]
//   node tools/tpl.mjs decode <source> <folder> [--apf <oga2.apf>]          image<i>.png for each image
//   node tools/tpl.mjs encode <out.tpl> <png>[:<format>[:<palette>]] ...     a TPL with one image per PNG
//   node tools/tpl.mjs replace <source> <out.tpl> <i>=<png>[:<format>[:<palette>]][@fit] ... [--apf <oga2.apf>]
//   node tools/tpl.mjs selftest [--apf <oga2.apf>]
//
// <source> is a .tpl file, a pack file (`x.pac#<entry>`), or an archive path of oga2.apf (`battle/vs/eng_nam_1p.pac`;
// `#<entry>` when the pack holds more than one .tpl entry). --apf defaults to data/extract/files/oga2.apf.
// <format>: i4 i8 ia4 ia8 rgb565 rgb5a3 rgba8 c4 c8 cmpr (encode: default c8); <palette>: rgb5a3 (default) rgb565 ia8.
// `replace` keeps each image's own format and palette format unless given, and its header fields (wrap, filter, LOD);
// `@fit` fits the PNG to the image's size (area average). The index after the last image appends one.
//
// selftest (headless; the disc part is skipped without oga2.apf): the channel tables invert their expansion; synthetic
// pictures in every format come back exactly where the format can hold them (CMPR within a tolerance); quantisation of a
// picture with more colours than the palette; PNG read / write in the colour types; then on the game's own TPLs (read
// from the disc at test time, never stored): each parsed file written again is byte-identical, and each image decoded,
// encoded again in its own format (and palette format) and decoded matches the first decode: exactly for C4, C8, IA4,
// RGB5A3 (their colours are the format's own), CMPR within mean 1.0 and max 48 per channel.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import * as gx from './gxtex.mjs';
import * as fsm from './fsm.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const DEFAULT_APF = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');

// The TPL bytes of a source and a label.
export function readSource(source, apf = DEFAULT_APF) {
  const [file, entry] = source.split('#');
  let pack;
  if (fs.existsSync(file) && fs.statSync(file).isFile()) {
    const buf = fs.readFileSync(file);
    if (buf.length >= 4 && buf.readUInt32BE(0) === gx.TPL_MAGIC) return { tpl: buf, label: file };
    pack = buf;
  } else {
    if (!fs.existsSync(apf)) throw new Error(`${file} is no file and there is no ${apf}`);
    pack = fsm.readApfFile(apf, file.toLowerCase().replace(/\\/g, '/').replace(/^\//, ''));
    if (!pack) throw new Error(`oga2.apf has no ${file}`);
  }
  const tpls = fsm.pacEntries(pack).filter((e) => (entry ? e.name.toLowerCase() === entry.toLowerCase() : /\.tpl2?$/i.test(e.name)));
  if (tpls.length !== 1) throw new Error(`${file}: ${tpls.length} entries ${entry ? `named ${entry}` : 'named *.tpl'} (name one with #<entry>)`);
  return { tpl: fsm.entryData(pack, tpls[0]), label: `${file}#${tpls[0].name}`, entry: tpls[0] };
}

const describe = (im, i) => `${i}: ${im.width} x ${im.height} ${gx.FORMAT_NAME[im.format]}` +
  (im.palette ? ` + ${im.palette.count} ${gx.PALETTE_NAME[im.palette.format]}` : '') +
  ` wrap ${im.wrapS}/${im.wrapT} filter ${im.minFilter}/${im.magFilter} lod ${im.minLod}-${im.maxLod}`;

function parsePictureArg(arg) {
  const m = /^(?:(\d+)=)?(.+?)(?::([a-z0-9]+))?(?::([a-z0-9]+))?(@fit)?$/i.exec(arg);
  if (!m) throw new Error(`cannot read ${arg}`);
  return { image: m[1] === undefined ? undefined : Number(m[1]), file: m[2], format: m[3], palette: m[4], fit: !!m[5] };
}

// ---------------------------------------------------------------------------------------------------- selftest
// The problems found (an empty list: pass); lines go to log. tools/mods-check.mjs runs it as the headless case tpl-tool.
export function selftest(apf = DEFAULT_APF, log = console.log) {
  const problems = [];
  const check = (ok, what) => { if (!ok) problems.push(what); };
  // 1. The tables.
  for (const [bits, e, q] of [[3, gx.e3, gx.q3], [4, gx.e4, gx.q4], [5, gx.e5, gx.q5], [6, gx.e6, gx.q6]]) {
    for (let n = 0; n < 1 << bits; n++) check(q[e(n)] === n, `q${bits}[e${bits}(${n})] = ${q[e(n)]}`);
  }
  for (let v = 0; v < 0x10000; v++) {
    const c = new Uint8Array(4);
    gx.fromRgb5a3(v, c, 0);
    const back = gx.rgb5a3(c[0], c[1], c[2], c[3]);
    const w = new Uint8Array(4);
    gx.fromRgb5a3(back, w, 0);
    if (c.some((x, k) => x !== w[k])) { check(false, `RGB5A3 0x${v.toString(16)} does not come back`); break; }
  }
  // 2. Synthetic pictures.
  const make = (w, h, fn) => { const rgba = new Uint8Array(w * h * 4); for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) rgba.set(fn(x, y), (y * w + x) * 4); return { width: w, height: h, rgba }; };
  const snap = (pic, fn) => make(pic.width, pic.height, (x, y) => fn(...pic.rgba.subarray((y * pic.width + x) * 4, (y * pic.width + x) * 4 + 4)));
  const grad = make(37, 23, (x, y) => [x * 7 & 255, y * 11 & 255, (x * y) & 255, (x * 5 + y * 3) & 255]);
  const grey = snap(grad, (r, g, b, a) => { const l = gx.luminance(r, g, b); return [l, l, l, a]; });
  const cases = [
    ['I4', snap(grey, (r, g, b) => { const v = gx.e4(gx.q4[r]); return [v, v, v, v]; })],
    ['I8', snap(grey, (r) => [r, r, r, r])],
    ['IA4', snap(grey, (r, g, b, a) => { const v = gx.e4(gx.q4[r]); return [v, v, v, gx.e4(gx.q4[a])]; })],
    ['IA8', grey],
    ['RGB565', snap(grad, (r, g, b) => [gx.e5(gx.q5[r]), gx.e6(gx.q6[g]), gx.e5(gx.q5[b]), 255])],
    ['RGB5A3', snap(grad, (r, g, b, a) => { const c = new Uint8Array(4); gx.fromRgb5a3(gx.rgb5a3(r, g, b, a), c, 0); return [...c]; })],
    ['RGBA8', grad],
  ];
  for (const [name, pic] of cases) {
    const back = gx.decodeImage(gx.encodeImage(pic, name));
    const d = gx.compare(pic, back, false);
    check(d.max === 0, `${name}: a representable picture comes back with max ${d.max}`);
  }
  // Palettes: 16 / 256 colours exactly; a picture with more colours within a tolerance; a transparent entry kept.
  const few = make(40, 30, (x, y) => { const k = (x >> 3) + (y >> 3) * 5; const c = new Uint8Array(4); gx.fromRgb5a3(((k * 2654435761) >>> 16) & 0xFFFF, c, 0); return [...c]; });
  const few16 = make(19, 13, (x, y) => { const k = (x + y) & 15; return k === 0 ? [0, 0, 0, 0] : [gx.e5(k), gx.e5(31 - k), gx.e5(k * 2 & 31), 255]; });
  for (const [name, pic] of [['C8', few], ['C4', few16], ['C8', few16]]) {
    const enc = gx.encodeImage(pic, name);
    const d = gx.compare(pic, gx.decodeImage(enc));
    check(d.max === 0, `${name}: a picture with ${name === 'C4' ? 16 : 20} colours comes back with max ${d.max}`);
    check(enc.palette.count === gx.paletteSize(gx.formatOf(name)), `${name}: palette count ${enc.palette.count}`);
  }
  const many = make(96, 80, (x, y) => (x < 8 && y < 8 ? [0, 0, 0, 0] : [x * 2.6 | 0, y * 3.1 | 0, (x + y) * 1.4 | 0, 255]));
  const manyColours = new Set(Array.from({ length: 96 * 80 }, (_, i) => many.rgba.subarray(i * 4, i * 4 + 4).join())).size;
  for (const [name, limit] of [['C8', 3], ['C4', 14]]) {
    const enc = gx.encodeImage(many, name);
    const back = gx.decodeImage(enc), d = gx.compare(many, back);
    check(d.mean <= limit, `${name}: a ${manyColours}-colour gradient comes back with mean ${d.mean.toFixed(2)} (at most ${limit})`);
    check(back.rgba[3] === 0 && back.rgba[(7 * 96 + 7) * 4 + 3] === 0, `${name}: the transparent corner is not transparent`);
    log(`tpl selftest: ${name} of a 96 x 80 gradient with ${manyColours} colours: mean ${d.mean.toFixed(2)}, max ${d.max}`);
  }
  // CMPR: two-colour blocks exactly, a gradient within a tolerance, transparency kept.
  const blocks = make(64, 48, (x, y) => (((x >> 2) + (y >> 2)) & 1 ? [gx.e5(20), gx.e6(40), gx.e5(9), 255] : [gx.e5(3), gx.e6(60), gx.e5(30), 255]));
  check(gx.compare(blocks, gx.decodeImage(gx.encodeImage(blocks, 'CMPR'))).max === 0, 'CMPR: blocks of one 565 colour do not come back exactly');
  const cm = gx.compare(many, gx.decodeImage(gx.encodeImage(many, 'CMPR')));
  check(cm.mean <= 2, `CMPR: the gradient comes back with mean ${cm.mean.toFixed(2)}`);
  log(`tpl selftest: CMPR of the gradient: mean ${cm.mean.toFixed(2)}, max ${cm.max}`);
  const odd = make(13, 7, (x, y) => [200, 10 * x, 30 * y, 255]);
  check(gx.compare(odd, gx.decodeImage(gx.encodeImage(odd, 'CMPR'))).mean <= 4, 'CMPR: a 13 x 7 two-way gradient (padding blocks) within mean 4');
  // 3. TPL and PNG.
  const tpl = gx.writeTpl({ images: [gx.encodeImage(few, 'C8'), gx.encodeImage(grad, 'RGB5A3'), gx.encodeImage(few16, 'C4', { palette: 'RGB565' })] });
  const parsed = gx.parseTpl(tpl);
  check(parsed.images.length === 3 && parsed.images[2].palette.format === gx.PALETTE_FORMAT.RGB565, 'TPL: three images read back');
  check(gx.writeTpl(parsed).equals(tpl), 'TPL: written again differs');
  const replaced = gx.parseTpl(gx.replacePictures(tpl, [{ image: 1, picture: many, fit: true }, { image: 3, picture: few }]));
  check(replaced.images.length === 4 && replaced.images[1].width === 37 && replaced.images[1].format === 5 && replaced.images[3].format === 9,
    'replacePictures: image 1 fitted in its own format, image 3 appended as C8');
  let threw = false;
  try { gx.replacePictures(tpl, [{ image: 5, picture: few }]); } catch { threw = true; }
  check(threw, 'replacePictures: image 5 of 3 is refused');
  const png = gx.readPng(gx.writePng(grad));
  check(gx.compare(png, grad, false).max === 0, 'PNG: RGBA written and read');
  log(`tpl selftest: synthetic checks done`);

  // 4. The game's own TPLs.
  if (!fs.existsSync(apf)) {
    log(`tpl selftest: no ${apf}; the disc checks are skipped`);
    return problems;
  }
  const samples = [
    'buff/char/char_sel_nam.pac', 'buff/char/char_sel_zor.pac', 'battle/vs/eng_nam_1p.pac', 'battle/vs/eng_luf_1p.pac',
    'buff/char/nam/sp_nam.pac', 'buff/char/luf/sp_luf.pac', 'battle/pause/cmd_nam.pac_eng', 'battle/vs/vs_nam_1p.pac',
    'battle/battle.pac', 'arena/ace_00.pac', 'stage/sfx_a_0.pac',
  ];
  const listing = fsm.apfListing(apf);
  const byFormat = {};
  let identical = 0, tpls = 0;
  for (const file of samples) {
    const pack = fsm.readApfFile(apf, file, listing);
    if (!pack) { check(false, `disc: oga2.apf has no ${file}`); continue; }
    let entries = fsm.pacEntries(pack).filter((e) => /\.tpl$/i.test(e.name));
    if (file === 'stage/sfx_a_0.pac') entries = entries.filter((e) => /^stg_sfx(nam|luf|zor)\.tpl$/i.test(e.name));
    for (const e of entries) {
      const bytes = fsm.entryData(pack, e);
      if (bytes.readUInt32BE(0) !== gx.TPL_MAGIC) continue;
      tpls++;
      const t = gx.parseTpl(bytes);
      if (gx.writeTpl(t).equals(bytes)) identical++;
      else problems.push(`disc: ${file}#${e.name} written again is not byte-identical`);
      t.images.forEach((im, i) => {
        const first = gx.decodeImage(im);
        const again = gx.encodeImage(first, im.format, { palette: im.palette?.format });
        const d = gx.compare(first, gx.decodeImage(again));
        const name = gx.FORMAT_NAME[im.format] + (im.palette ? `+${gx.PALETTE_NAME[im.palette.format]}` : '');
        const s = (byFormat[name] ??= { images: 0, texels: 0, worstMean: 0, worstMax: 0, differing: 0, at: '' });
        s.images++; s.texels += im.width * im.height; s.differing += d.differing;
        if (d.mean > s.worstMean) { s.worstMean = d.mean; s.at = `${file}#${e.name} ${i}`; }
        s.worstMax = Math.max(s.worstMax, d.max);
        const exact = im.format !== gx.FORMAT.CMPR;
        if (exact ? d.max !== 0 : d.mean > 1.0 || d.max > 48) {
          problems.push(`disc: ${file}#${e.name} image ${i} (${describe(im, i)}): decode -> encode -> decode mean ${d.mean.toFixed(3)} max ${d.max}`);
        }
      });
    }
  }
  log(`tpl selftest: disc: ${tpls} TPL entries of ${samples.length} packs, ${identical} written again byte-identical`);
  for (const [name, s] of Object.entries(byFormat)) {
    log(`tpl selftest: disc: ${name}: ${s.images} images, ${s.texels} texels, round trip worst mean ${s.worstMean.toFixed(3)} (${s.at || '-'}), worst max ${s.worstMax}, ${s.differing} texels differ`);
  }
  for (const need of ['C4+RGB5A3', 'C8+RGB5A3', 'CMPR', 'IA4', 'RGB5A3']) check(byFormat[need], `disc: no ${need} image among the samples`);
  return problems;
}

// ---------------------------------------------------------------------------------------------------- main
async function main() {
  const args = process.argv.slice(2);
  const opt = (name) => { const i = args.indexOf(name); if (i < 0) return undefined; const v = args[i + 1]; args.splice(i, 2); return v; };
  const apf = opt('--apf') ?? DEFAULT_APF;
  const [cmd, ...rest] = args;
  if (cmd === 'info' && rest.length === 1) {
    const { tpl, label } = readSource(rest[0], apf);
    const t = gx.parseTpl(tpl);
    console.log(`${label}: ${t.images.length} images, ${tpl.length} bytes`);
    t.images.forEach((im, i) => console.log(`  ${describe(im, i)}`));
  } else if (cmd === 'decode' && rest.length === 2) {
    const { tpl, label } = readSource(rest[0], apf);
    fs.mkdirSync(rest[1], { recursive: true });
    gx.parseTpl(tpl).images.forEach((im, i) => {
      const file = path.join(rest[1], `image${i}.png`);
      fs.writeFileSync(file, gx.writePng(gx.decodeImage(im)));
      console.log(`${label} ${describe(im, i)} -> ${file}`);
    });
  } else if (cmd === 'encode' && rest.length >= 2) {
    const images = rest.slice(1).map((a) => {
      const p = parsePictureArg(a);
      const enc = gx.encodeImage(gx.readPng(fs.readFileSync(p.file)), p.format ?? 'C8', { palette: p.palette });
      return { ...enc, wrapS: 0, wrapT: 0, minFilter: 1, magFilter: 1 };
    });
    const out = gx.writeTpl({ images });
    fs.writeFileSync(rest[0], out);
    console.log(`${rest[0]}: ${images.length} images, ${out.length} bytes`);
    images.forEach((im, i) => console.log(`  ${describe(im, i)}`));
  } else if (cmd === 'replace' && rest.length >= 3) {
    const { tpl, label } = readSource(rest[0], apf);
    const edits = rest.slice(2).map((a) => {
      const p = parsePictureArg(a);
      if (p.image === undefined) throw new Error(`${a}: write <image>=<png>`);
      return { image: p.image, picture: gx.readPng(fs.readFileSync(p.file)), format: p.format, palette: p.palette, fit: p.fit };
    });
    const out = gx.replacePictures(tpl, edits);
    fs.writeFileSync(rest[1], out);
    console.log(`${label} -> ${rest[1]}: ${out.length} bytes`);
    gx.parseTpl(out).images.forEach((im, i) => console.log(`  ${describe(im, i)}`));
  } else if (cmd === 'selftest') {
    const t0 = Date.now();
    const problems = selftest(apf);
    for (const p of problems) console.log(`tpl selftest: FAIL ${p}`);
    console.log(`tpl selftest: ${problems.length ? 'FAIL' : 'pass'} (${((Date.now() - t0) / 1000).toFixed(1)} s)`);
    process.exit(problems.length ? 1 : 0);
  } else {
    console.error('usage: node tools/tpl.mjs info | decode | encode | replace | selftest ... (see the head of tools/tpl.mjs)');
    process.exit(2);
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((error) => { console.error(`tpl: ${error.message}`); process.exit(1); });
}
