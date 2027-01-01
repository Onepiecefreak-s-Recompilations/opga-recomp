#!/usr/bin/env node
// gci-check: is a One Piece Grand Adventure save file a plain vanilla save that Dolphin, real hardware and a vanilla
// runtime read (docs/mod-system-phase4.md step 6, docs/mod-system-design.md 13; the rules are the vault's
// entities/save-record "On the memory card" and "Id fields")?
//
//   node tools/gci-check.mjs <file.gci> [--json]
//
// It reads the file and projects/opga/tables.toml ([[record_field]] rows) and writes nothing. Exit code 0 when every
// check passes, 1 when one fails, 2 for a usage or read error. The checks:
//   - size: 0x6040 bytes (the 0x40-byte directory entry and three blocks);
//   - the directory entry: game "GOQE" maker "AF", file name "ONE PIECE:GRAND ADVENTURE", banner RGB5A3 at image
//     offset 0x40, one RGB5A3 icon with an animation speed, 3 blocks, comments at data offset 0;
//   - the comments: "ONE PIECE:GRAND ADVENTURE" and a date "MM/DD/YYYY hh:mm:ss";
//   - "GANB" at 0x2080, then 13 x the byte sum of the 0x23F0 record bytes at 0x2090, then two zero words;
//   - the record's size word 0x2218, and zeros from 0x4480 to the end;
//   - each [[record_field]] value in its vanilla range or empty (characters 0-0x17, supports 0-0x35, the field's empty
//     value; the high-score character also 0x19 and -1: runtime/include/mods/sanitiser.h); adventure.position has no
//     registry and is not checked;
//   - costumes owned (progress +0x4) bits 0-4 only, and every state word 0-4 (character, Treasure pages, supports,
//     stages, Special Games, the menu, Grand Battle, captain and Treasure lists, damage bonus conditions).
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const TABLES_TOML = path.join(ROOT, 'projects', 'opga', 'tables.toml');

export const GCI_SIZE = 0x6040;
export const RECORD = 0x2090;      // file offset of the record (data +0x50)
export const CARD_COPY = 0x23F0;   // bytes CreateSaveBuffer copies
export const RECORD_SIZE = 0x2218;
const FILE_NAME = 'ONE PIECE:GRAND ADVENTURE';
const VANILLA = { character: 0x18, support: 0x36 };

// The [[record_field]] rows of tables.toml: the keys of the format header (name, key, offset, stride, rows, count,
// width, empty), values as strings or integers.
export function readRecordFields(file = TABLES_TOML) {
  const rows = [];
  let row = null;
  for (const raw of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
    const line = raw.replace(/\s+#.*$/, '').trim();
    if (line.startsWith('[')) {
      row = line === '[[record_field]]' ? {} : null;
      if (row) rows.push(row);
      continue;
    }
    if (!row || !line || line.startsWith('#')) continue;
    const m = line.match(/^([a-z_]+)\s*=\s*(.+)$/);
    if (!m) continue;
    const value = m[2].trim();
    row[m[1]] = value.startsWith('"') ? JSON.parse(value) : Number(value.replaceAll('_', ''));
  }
  for (const r of rows) {
    for (const k of ['name', 'key', 'offset', 'stride', 'rows', 'count', 'width', 'empty']) {
      if (r[k] === undefined || (typeof r[k] === 'number' && Number.isNaN(r[k]))) throw new Error(`[[record_field]] ${r.name ?? '?'}: no ${k}`);
    }
  }
  return rows;
}

export function vanillaValue(field, value) {
  if (!(field.key in VANILLA)) return true;
  if (field.empty !== 'none' && value === field.empty) return true;
  if (value < VANILLA[field.key]) return true;
  return field.name === 'ranking.character' && (value === 0x19 || value === 0xFFFFFFFF);
}

const ascii = (buf, at, len) => buf.subarray(at, at + len).toString('latin1');
const nulPadded = (buf, at, len, text) => ascii(buf, at, text.length) === text && buf.subarray(at + text.length, at + len).every((b) => b === 0);
const hex = (v, w = 0) => `0x${v.toString(16).toUpperCase().padStart(w, '0')}`;

// The checks of one file's bytes: [{ name, ok, detail }].
export function checkGci(gci, fields = readRecordFields()) {
  const results = [];
  const add = (name, ok, detail) => results.push({ name, ok: !!ok, detail });
  add('size', gci.length === GCI_SIZE, `${hex(gci.length)} bytes (want ${hex(GCI_SIZE)})`);
  if (gci.length < RECORD + CARD_COPY) return results;
  add('game', ascii(gci, 0, 6) === 'GOQEAF', `"${ascii(gci, 0, 6)}"`);
  add('file name', nulPadded(gci, 0x08, 0x20, FILE_NAME), `"${ascii(gci, 0x08, 0x20).replace(/\0+$/, '')}"`);
  add('banner', (gci[0x07] & 3) === 2 && gci.readUInt32BE(0x2C) === 0x40, `format ${gci[0x07] & 3} (2 = RGB5A3), image offset ${hex(gci.readUInt32BE(0x2C))}`);
  const iconFormat = gci.readUInt16BE(0x30), iconSpeed = gci.readUInt16BE(0x32);
  add('icon', iconFormat === 2 && (iconSpeed & 3) !== 0 && (iconSpeed >> 2) === 0, `formats ${hex(iconFormat, 4)} (one RGB5A3 icon), speeds ${hex(iconSpeed, 4)}`);
  add('blocks', gci.readUInt16BE(0x38) === 3 && gci.readUInt32BE(0x3C) === 0, `${gci.readUInt16BE(0x38)} blocks, comments at ${hex(gci.readUInt32BE(0x3C))}`);
  const date = ascii(gci, 0x60, 0x20);
  add('comments', nulPadded(gci, 0x40, 0x20, FILE_NAME) && /^\d\d\/\d\d\/\d{4} \d\d:\d\d:\d\d\n?\0*$/.test(date),
    `"${ascii(gci, 0x40, 0x20).replace(/\0+$/, '')}", "${date.replace(/\n?\0+$/, '')}"`);
  let sum = 0;
  for (let i = RECORD; i < RECORD + CARD_COPY; i++) sum += gci[i];
  const stored = gci.readUInt32BE(0x2084);
  add('checksum', ascii(gci, 0x2080, 4) === 'GANB' && stored === (13 * sum) >>> 0 && gci.readUInt32BE(0x2088) === 0 && gci.readUInt32BE(0x208C) === 0,
    `"${ascii(gci, 0x2080, 4)}", stored ${hex(stored, 8)}, 13 x ${hex(sum)} = ${hex((13 * sum) >>> 0, 8)}`);
  add('size word', gci.readUInt32BE(RECORD) === RECORD_SIZE, hex(gci.readUInt32BE(RECORD), 8));
  add('tail', gci.subarray(RECORD + CARD_COPY).every((b) => b === 0), `0x${(RECORD + CARD_COPY).toString(16)}-end zero`);
  for (const field of fields) {
    if (!(field.key in VANILLA)) { add(`field ${field.name}`, true, `not checked (key ${field.key} has no vanilla range)`); continue; }
    const bad = [];
    for (let r = 0; r < field.rows; r++) {
      for (let i = 0; i < field.count; i++) {
        const at = RECORD + field.offset + field.stride * r + field.width * i;
        const value = field.width === 1 ? gci[at] : gci.readUInt32BE(at);
        if (!vanillaValue(field, value)) bad.push(`row ${r} [${i}] = ${hex(value)}`);
      }
    }
    add(`field ${field.name}`, bad.length === 0, bad.length ? bad.slice(0, 8).join(', ') + (bad.length > 8 ? `, ... (${bad.length})` : '') : `${field.rows * field.count} values vanilla or empty`);
  }
  const rec = (o) => RECORD + o;
  const costumes = [];
  for (let c = 0; c < 24; c++) { const v = gci[rec(0xD08 + 0x34 * c + 4)]; if (v & ~0x1F) costumes.push(`character ${hex(c)} = ${hex(v, 2)}`); }
  add('costumes', costumes.length === 0, costumes.length ? costumes.join(', ') : 'bits 0-4 only');
  const words = [];
  for (let c = 0; c < 24; c++) { words.push([`character ${hex(c)} state`, 0xD08 + 0x34 * c + 8]); for (let k = 0; k < 5; k++) words.push([`character ${hex(c)} Treasure page ${k}`, 0xD08 + 0x34 * c + 0x18 + 4 * k]); }
  for (let s = 0; s < 54; s++) words.push([`support ${hex(s)} owner state`, 0x11E8 + 0x10 * s + 4], [`support ${hex(s)} list state`, 0x11E8 + 0x10 * s + 8]);
  for (let s = 0; s < 20; s++) words.push([`stage ${hex(s)}`, 0x1548 + 4 * s]);
  for (let g = 0; g < 16; g++) words.push([`special game ${hex(g)}`, 0x1598 + 4 * g]);
  for (const [name, at, n] of [['main menu', 0x15D8, 5], ['Grand Battle', 0x1600, 6], ['captain', 0x1630, 5], ['Treasure', 0x20BC, 3]]) {
    for (let k = 0; k < n; k++) words.push([`${name} entry ${k}`, at + 8 * k + 4]);
  }
  for (let d = 0; d < 22; d++) words.push([`damage bonus ${d}`, 0x213C + 4 * d]);
  const states = words.filter(([, o]) => gci.readUInt32BE(rec(o)) > 4).map(([n, o]) => `${n} = ${hex(gci.readUInt32BE(rec(o)))}`);
  add('states', states.length === 0, states.length ? states.slice(0, 8).join(', ') + (states.length > 8 ? `, ... (${states.length})` : '') : `${words.length} state words 0-4`);
  return results;
}

function main() {
  const args = process.argv.slice(2);
  const json = args.includes('--json');
  const files = args.filter((a) => a !== '--json');
  if (files.length !== 1) {
    console.error('usage: node tools/gci-check.mjs <file.gci> [--json]');
    process.exit(2);
  }
  let gci;
  try {
    gci = fs.readFileSync(files[0]);
  } catch (error) {
    console.error(`gci-check: cannot read ${files[0]}: ${error.message}`);
    process.exit(2);
  }
  const results = checkGci(gci);
  const failed = results.filter((r) => !r.ok).length;
  if (json) console.log(JSON.stringify({ file: files[0], ok: failed === 0, results }, null, 2));
  else {
    for (const r of results) console.log(`${r.ok ? 'pass' : 'FAIL'}  ${r.name}: ${r.detail}`);
    console.log(`gci-check: ${results.length - failed}/${results.length} pass (${files[0]})`);
  }
  process.exit(failed ? 1 : 0);
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) main();
