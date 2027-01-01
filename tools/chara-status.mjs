#!/usr/bin/env node
// chara-status: a fighter's `<code>_status.bin` (0x160 bytes, pack entry type 0x28 slot 0 of chara/<set>_a.pac) as
// `status.toml` and back.
//   node tools/chara-status.mjs --check [--apf <oga2.apf>] [--dir <folder>]
//   node tools/chara-status.mjs --to-toml <source> [<out.toml>] [--apf <oga2.apf>]
//   node tools/chara-status.mjs --from-toml <in.toml> <out.bin> [--apf <oga2.apf>]
//   node tools/chara-status.mjs --selftest [--apf <oga2.apf>]
//
// <source> is a .bin file, a .pac file (its type 0x28 slot 0 entry), an archive path of oga2.apf (`chara/luf_1p_a.pac`)
// or `vanilla:<set>` (`vanilla:luf_1p` = chara/luf_1p_a.pac, `vanilla:snj_w_1p`). --apf defaults to
// data/extract/files/oga2.apf.
//
// A Node port of programs/ModResearch/r2/r2st.py (docs/mod-system-phase6.md I15, step 12); the layout is the vault's
// references/moveset-files "_status.bin (0x160 bytes)" and the names are those of docs/mod-system-design.md 12.2.3. It
// is an offline modder tool: a mod ships the .bin it writes in a derived `a` pack (a pack edit `op = "replace"`); the
// runtime never runs it. Every byte is a field, as in r2st.py; r2st.py's names map as follows: b09 -> unused_09,
// b0A -> bounce_factor, b0B -> slide_factor, b0C -> footstep_class, branch_0E -> cannot_swim, b0F -> unused_0F,
// b10 / b11 -> throw_grab_records, support_cmd / super_cmd / secret_cmd -> support_command / super_commands /
// secret_command, b1B_23 -> zero_1B, unread_* -> unused_*, run_pct -> run_percent, unread_2C + b32 ->
// frozen_shell_skip_parts (8 bytes), b38_3F -> zero_38, voice_pairs -> voices (24 pairs), win / crew_win / continue_ /
// adv_win / adv_win_special / intro / crew_intro / adv_intro / adv_intro_special -> win_voices / crew_win_voices /
// continue_voices / adventure_win_voices / adventure_win_special / intro_voices / crew_intro_voices /
// adventure_intro_voices / adventure_intro_special, tail -> zero_11C.
//
// --check     decodes and encodes every _status.bin of the chara packs of oga2.apf (79 files, one per model set) and
//             compares byte for byte, and the same through the TOML form (file -> TOML -> file); prints r2st.py's
//             non-zero census of the same files. With --dir, the *status*.bin files of that folder instead (r2st.py's
//             input). Exit 1 on any difference or when no file was read.
// --to-toml   writes the TOML form (to stdout without <out.toml>); --from-toml writes the .bin back from it.
// --selftest  the unit checks (no disc needed; with the disc also on vanilla:luf_1p): every field and every list element
//             edited through the TOML form changes exactly its own bytes; the unused fields and non-zero reserved ranges
//             are copied; `from`, short lists, flag names and booleans; the refusals (unknown key, missing key, range,
//             list length, a cue id string as a sound id).
//
// TOML form: one [status] table. Numbers are TOML integers (hex or decimal, a negative value for the signed fields);
// lists are arrays. `from = "<source>"` (optional; a file path is relative to the TOML's folder) takes every field
// not given from that file, so a mod's status.toml may list only what it changes; without `from` every field is required. Sound ids are the per-character
// ids before `GetCharaSoundIdOffset` (numbers only: a mod's cue ids go into character.toml [voices], resolved at run
// time, not into this file). Lists may be shorter than their length: the rest is filled (sound ids 0xFFFF, voice pairs
// [0xFFFF, 0xFFFF], Super commands -1, frozen parts 0). `flags` and `crew_flags` take an integer or an array of bit
// names and integers. The reserved ranges (+0x1B-+0x23, +0x38-+0x3F, +0x11C-+0x15F, 0 in every vanilla file, no reader)
// are written only when not zero, as `zero_<offset> = "<hex>"`.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { apfListing, pacEntries, entryData } from './fsm.mjs';
import { parseToml, FormatError } from './objreg.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const DEFAULT_APF = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
export const SIZE = 0x160;
export const TYPE = 0x28, SLOT = 0;   // pack entry type and key word 2 (CharaUnpac::UnpackUserBin 800438CC)

const USAGE = [
  'node tools/chara-status.mjs --check [--apf <oga2.apf>] [--dir <folder>]',
  'node tools/chara-status.mjs --to-toml <source> [<out.toml>] [--apf <oga2.apf>]',
  'node tools/chara-status.mjs --from-toml <in.toml> <out.bin> [--apf <oga2.apf>]',
  'node tools/chara-status.mjs --selftest [--apf <oga2.apf>]',
];

const assert = (ok, why) => { if (!ok) throw new FormatError(why); };
const hex = (v, w = 0) => `0x${(v >>> 0).toString(16).toUpperCase().padStart(w, '0')}`;
const WIDTH = { s8: 1, u8: 1, s16: 2, u16: 2, u32: 4, zero: 1 };

// Bit names of +0x06 (masks read by ApplyHit 8003B47C, RingOutMain 8002C13C, SetupFighter 80036184) and +0x118.
export const FLAG_BITS = { no_damage_from_flag_1000: 0x2, no_water_ringout_loss: 0x10, body_flag_200000: 0x100 };
export const CREW_BITS = { crew_voice_pairing: 0x1, ringout_ends_mode_timer: 0x20 };

// [name, offset, type, count, fill, note]; count null = a scalar, 'pairs' in the type = u16 pairs.
export const FIELDS = [
  ['unused_00', 0x00, 's16', null, null, 'no reader (90-200 per fighter)'],
  ['unused_02', 0x02, 's16', null, null, 'no reader (60 in all files)'],
  ['max_hp', 0x04, 's16', null, null, 'CharaParam::Create 800936B4'],
  ['flags', 0x06, 'u16', null, null, 'bits: 0x2 no_damage_from_flag_1000, 0x10 no_water_ringout_loss, 0x100 body_flag_200000; 0x1, 0x8, 0x20, 0x200 read, unnamed'],
  ['percent_08', 0x08, 'u8', null, null, 'x 0.01, GetBasePercent8 8009700C'],
  ['unused_09', 0x09, 'u8', null, null, 'no reader (2 in all files)'],
  ['bounce_factor', 0x0A, 'u8', null, null, 'index 0-2 into 0x80326D20, DamageMain 8003EDB4'],
  ['slide_factor', 0x0B, 'u8', null, null, 'index 0-4 into 0x80326D2C, DamageMain 8003EDCC'],
  ['footstep_class', 0x0C, 'u8', null, null, '0-3, CharaStateFx::Init 80082AC0'],
  ['body_mode', 0x0D, 'u8', null, null, '1: fighter +0x224 |= 0x200, 2: |= 0x400 (SetupFighter)'],
  ['cannot_swim', 0x0E, 'u8', null, null, '1: water ring-out costs 350 HP (RingOutMain 8002BFD0); branch condition 0x13'],
  ['unused_0F', 0x0F, 'u8', null, null, 'no reader (0-1)'],
  ['throw_grab_records', 0x10, 'u8', 2, null, 'grab record 0-9 of throw commands 0x13 / 0x14, CreateGrabTrailHit 8002DFB4'],
  ['support_command', 0x12, 's8', null, null, 'support command id, GetBaseByte12 80096F3C'],
  ['super_commands', 0x13, 's8', 6, -1, 'Super command ids, -1 none, GetBaseByte13ByIndex 80096ED4'],
  ['secret_command', 0x19, 's8', null, null, 'Secret command id, GetBaseByte19 80096E6C'],
  ['fire_body', 0x1A, 'u8', null, null, '1 only for Ace (OnHitReceived 8003C3C0, ApplyHit 8003B3F0)'],
  ['zero_1B', 0x1B, 'zero', 9, null, 'reserved'],
  ['unused_24', 0x24, 's16', null, null, 'no reader (90-103)'],
  ['run_percent', 0x26, 's16', null, null, 'RunMain 80030128, AirMoveMain 8002FDC0'],
  ['run_start_steps', 0x28, 's8', 2, null, 'run-start motion frames of the step cues, -1 none (RunMain)'],
  ['run_loop_steps', 0x2A, 's8', 2, null, 'run-loop motion frames of the step cues, -1 none (RunMain)'],
  ['frozen_shell_skip_parts', 0x2C, 'u8', 8, 0, 'body parts without an ice block, 0-ended, CharaStateFx::Update 80084184'],
  ['idle_voice_delay', 0x34, 's16', null, null, 'long-idle voice timing, StandMain 800311F4'],
  ['idle_voice_stop', 0x36, 's16', null, null, 'long-idle frame of StopVoice(0x10), -1 never (StandMain)'],
  ['zero_38', 0x38, 'zero', 8, null, 'reserved'],
  ['voices', 0x40, 'u16pairs', 24, [0xFFFF, 0xFFFF], 'slot n: two sound ids (PickVoiceId 80091F68)'],
  ['win_voices', 0xA0, 'u16', 6, 0xFFFF, 'PickWinVoice 80099468, ends at 0xFFFF'],
  ['crew_win_voices', 0xAC, 'u16', 4, 0xFFFF, 'when both fighters have crew_flags bit 0x1'],
  ['unused_B4', 0xB4, 'u16', 8, 0xFFFF, 'no reader'],
  ['continue_voices', 0xC4, 'u16', 2, 0xFFFF, 'PickContinueVoice 80098EBC'],
  ['adventure_win_voices', 0xC8, 'u16', 9, 0xFFFF, 'PickWinVoiceAdv 80098CE0'],
  ['adventure_win_special', 0xDA, 'u16', 3, 0xFFFF, 'PickWinVoiceAdvSpecial 80098B44'],
  ['intro_voices', 0xE0, 'u16', 8, 0xFFFF, 'PickIntroVoice 80098F8C'],
  ['crew_intro_voices', 0xF0, 'u16', 3, 0xFFFF, 'when both fighters have crew_flags bit 0x1'],
  ['unused_F6', 0xF6, 'u16', 6, 0xFFFF, 'no reader'],
  ['adventure_intro_voices', 0x102, 'u16', 8, 0xFFFF, 'PickIntroVoiceAdv 8009891C'],
  ['adventure_intro_special', 0x112, 'u16', 3, 0xFFFF, 'PickIntroVoiceAdvSpecial 80098764'],
  ['crew_flags', 0x118, 'u32', null, null, 'bits: 0x1 crew_voice_pairing, 0x20 ringout_ends_mode_timer'],
  ['zero_11C', 0x11C, 'zero', 0x44, null, 'reserved'],
].map(([name, offset, type, count, fill, note]) => {
  const pairs = type === 'u16pairs';
  const t = pairs ? 'u16' : type;
  const size = type === 'zero' ? count : WIDTH[t] * (count ?? 1) * (pairs ? 2 : 1);
  return { name, offset, type: t, pairs, count, fill, note, size };
});

// The layout covers all 0x160 bytes in order (r2st.py's assert on the struct size).
{
  let o = 0;
  for (const f of FIELDS) { if (f.offset !== o) throw new Error(`chara-status: layout gap at ${hex(o)} (${f.name})`); o += f.size; }
  if (o !== SIZE) throw new Error(`chara-status: layout is ${hex(o)} bytes, not ${hex(SIZE)}`);
}
const BY_NAME = new Map(FIELDS.map((f) => [f.name, f]));

function get(d, o, t) {
  switch (t) {
    case 's8': return d.readInt8(o);
    case 'u8': return d[o];
    case 's16': return d.readInt16BE(o);
    case 'u16': return d.readUInt16BE(o);
    default: return d.readUInt32BE(o);
  }
}
function range(t) {
  const w = WIDTH[t] * 8;
  return t[0] === 's' ? [-(2 ** (w - 1)), 2 ** w - 1] : [0, 2 ** w - 1];
}
function put(d, o, t, v, what) {
  if (typeof v === 'boolean' && t === 'u8') v = v ? 1 : 0;
  assert(typeof v !== 'string', `${what}: ${JSON.stringify(v)} is a string; sound ids and values here are numbers ` +
    '(a cue id goes into character.toml [voices], resolved at run time)');
  assert(Number.isInteger(v), `${what} must be an integer`);
  const [lo, hi] = range(t);
  assert(v >= lo && v <= hi, `${what} = ${v} is out of range ${lo}..${hi}`);
  const w = WIDTH[t], u = v < 0 ? v + 2 ** (w * 8) : v;
  if (w === 1) d[o] = u; else if (w === 2) d.writeUInt16BE(u, o); else d.writeUInt32BE(u, o);
}

// ---- decode / encode (r2st.py dec / enc) ----

export function decode(d) {
  assert(Buffer.isBuffer(d) && d.length === SIZE, `a _status.bin is ${hex(SIZE)} bytes, not ${d?.length}`);
  const m = {};
  for (const f of FIELDS) {
    if (f.type === 'zero') { m[f.name] = Buffer.from(d.subarray(f.offset, f.offset + f.size)); continue; }
    if (f.count === null) { m[f.name] = get(d, f.offset, f.type); continue; }
    const w = WIDTH[f.type], out = [];
    for (let i = 0; i < f.count; i++) {
      const o = f.offset + i * w * (f.pairs ? 2 : 1);
      out.push(f.pairs ? [get(d, o, f.type), get(d, o + w, f.type)] : get(d, o, f.type));
    }
    m[f.name] = out;
  }
  return m;
}

export function encode(m) {
  const d = Buffer.alloc(SIZE);
  for (const f of FIELDS) {
    const v = m[f.name];
    assert(v !== undefined, `${f.name} is missing`);
    if (f.type === 'zero') {
      assert(Buffer.isBuffer(v) && v.length === f.size, `${f.name} is ${f.size} bytes`);
      v.copy(d, f.offset);
      continue;
    }
    if (f.count === null) { put(d, f.offset, f.type, v, f.name); continue; }
    assert(Array.isArray(v) && v.length === f.count, `${f.name} has ${f.count} entries`);
    const w = WIDTH[f.type];
    v.forEach((x, i) => {
      const o = f.offset + i * w * (f.pairs ? 2 : 1);
      if (f.pairs) {
        assert(Array.isArray(x) && x.length === 2, `${f.name}[${i}] is a pair`);
        put(d, o, f.type, x[0], `${f.name}[${i}][0]`);
        put(d, o + w, f.type, x[1], `${f.name}[${i}][1]`);
      } else put(d, o, f.type, x, `${f.name}[${i}]`);
    });
  }
  return d;
}

// ---- TOML form ----

const bitNames = (v, bits) => Object.entries(bits).filter(([, b]) => v & b).map(([n]) => n);
function valueText(f, v) {
  if (f.type === 'u16' || f.type === 'u32') return hex(v, WIDTH[f.type] * 2);
  if (f.type === 's8' && (f.name.endsWith('_command') || f.name === 'super_commands')) return v < 0 ? String(v) : hex(v, 2);
  if (f.name === 'frozen_shell_skip_parts') return hex(v, 2);
  return String(v);
}
const VOICE_SLOTS = { 3: 'ring-out on ground', 4: 'ring-out in water', 5: 'PlayVoiceEntry5', 8: 'dash', 9: 'grab',
  0xA: 'held-item release', 0xB: 'item effect', 0xC: 'item effect', 0xD: 'blown away', 0xE: 'jump', 0x10: 'long idle',
  0x11: 'held-item use', 0x12: 'item effect', 0x13: 'support call', 0x14: 'support call' };

export function toToml(m, shown = '') {
  const o = [`# chara-status: ${shown || 'a _status.bin'} (tools/chara-status.mjs --from-toml writes it back).`,
    '# Layout: vault references/moveset-files "_status.bin"; names: docs/mod-system-design.md 12.2.3.', '[status]'];
  for (const f of FIELDS) {
    const v = m[f.name];
    const at = `+${hex(f.offset, 2)}`;
    if (f.type === 'zero') {
      if (v.some((b) => b !== 0)) o.push(`${f.name} = "${v.toString('hex').toUpperCase()}"  # ${at} ${f.note}: not zero in this file`);
      continue;
    }
    if (f.count === null) {
      let note = f.note;
      if (f.name === 'flags' && bitNames(v, FLAG_BITS).length) note = `set: ${bitNames(v, FLAG_BITS).join(', ')}; ${note}`;
      if (f.name === 'crew_flags' && bitNames(v, CREW_BITS).length) note = `set: ${bitNames(v, CREW_BITS).join(', ')}; ${note}`;
      o.push(`${f.name} = ${valueText(f, v)}  # ${at} ${note}`);
      continue;
    }
    if (f.pairs) {
      o.push(`${f.name} = [  # ${at} ${f.note}`);
      v.forEach(([a, b], i) => o.push(`  [${hex(a, 4)}, ${hex(b, 4)}],  # ${hex(i, 2)}${VOICE_SLOTS[i] ? ` ${VOICE_SLOTS[i]}` : ''}`));
      o.push(']');
      continue;
    }
    let list = v;
    if (f.name === 'frozen_shell_skip_parts') { list = [...v]; while (list.length && list[list.length - 1] === 0) list.pop(); }
    o.push(`${f.name} = [${list.map((x) => valueText(f, x)).join(', ')}]  # ${at} ${f.note}`);
  }
  return `${o.join('\n')}\n`;
}

function bitsValue(v, bits, what) {
  if (!Array.isArray(v)) return v;
  let r = 0;
  for (const x of v) {
    if (typeof x === 'string') { assert(x in bits, `${what}: unknown bit name ${x} (known: ${Object.keys(bits).join(', ')})`); r |= bits[x]; }
    else { assert(Number.isInteger(x) && x >= 0, `${what}: ${x} is not a bit name or a mask`); r |= x; }
  }
  return r >>> 0;
}

// The TOML text -> the model; `from` loads its base through loadSource (apf for vanilla: and archive paths).
export function fromTomlModel(text, apf = DEFAULT_APF, dir = null) {
  const doc = parseToml(text);
  for (const k of Object.keys(doc)) assert(k === 'status', `unknown table [${k}] (a status.toml has one [status] table)`);
  const t = doc.status;
  assert(t && typeof t === 'object' && !Array.isArray(t), 'the TOML has no [status] table');
  for (const k of Object.keys(t)) assert(k === 'from' || BY_NAME.has(k), `unknown key ${k} in [status]`);
  let from = t.from;
  if (from !== undefined && dir && !/^vanilla:|^chara\//i.test(String(from)) && !path.isAbsolute(String(from))) from = path.resolve(dir, String(from));
  const base = from !== undefined ? decode(loadSource(String(from), apf).data) : null;
  const m = {};
  for (const f of FIELDS) {
    let v = t[f.name];
    if (v === undefined) {
      if (base) { m[f.name] = base[f.name]; continue; }
      if (f.type === 'zero') { m[f.name] = Buffer.alloc(f.size); continue; }
      assert(false, `${f.name} is missing (give it, or from = "<source>")`);
    }
    if (f.type === 'zero') {
      assert(typeof v === 'string' && /^[0-9A-Fa-f\s]*$/.test(v), `${f.name} is a hex string`);
      const b = Buffer.from(v.replace(/\s+/g, ''), 'hex');
      assert(b.length === f.size, `${f.name} is ${f.size} bytes, not ${b.length}`);
      m[f.name] = b;
      continue;
    }
    if (f.count === null) {
      if (f.name === 'flags') v = bitsValue(v, FLAG_BITS, f.name);
      if (f.name === 'crew_flags') v = bitsValue(v, CREW_BITS, f.name);
      m[f.name] = v;
      continue;
    }
    assert(Array.isArray(v), `${f.name} is an array of ${f.count}`);
    assert(v.length <= f.count, `${f.name} has ${v.length} entries, at most ${f.count}`);
    assert(v.length === f.count || f.fill !== null, `${f.name} has ${v.length} entries, exactly ${f.count}`);
    const list = [...v];
    while (list.length < f.count) list.push(Array.isArray(f.fill) ? [...f.fill] : f.fill);
    if (f.pairs) for (let i = 0; i < list.length; i++) if (Number.isInteger(list[i])) list[i] = [list[i], 0];
    m[f.name] = list;
  }
  return m;
}
export const fromToml = (text, apf = DEFAULT_APF, dir = null) => encode(fromTomlModel(text, apf, dir));

// ---- sources ----

// The status entry of a .pac buffer (type 0x28, key word 2 = 0; the later of two wins, as extract.py writes them).
export function packStatus(d, shown) {
  const e = pacEntries(d).filter((x) => x.type === TYPE && x.keys[2] === SLOT).pop();
  if (!e) throw new Error(`${shown} has no type 0x28 slot 0 entry (_status.bin)`);
  return { name: e.name, data: entryData(d, e) };
}

function readApf(apf, inner, listing = apfListing(apf)) {
  const f = listing.find((x) => x.path === inner.toLowerCase());
  if (!f) return null;
  const fd = fs.openSync(apf, 'r');
  const d = Buffer.alloc(f.size);
  fs.readSync(fd, d, 0, f.size, f.offset);
  fs.closeSync(fd);
  return d;
}

// <source> -> { data, shown }.
export function loadSource(source, apf = DEFAULT_APF) {
  if (fs.existsSync(source) && fs.statSync(source).isFile()) {
    const d = fs.readFileSync(source);
    if (source.toLowerCase().endsWith('.pac')) { const e = packStatus(d, source); return { data: e.data, shown: `${source} ${e.name}` }; }
    return { data: d, shown: source };
  }
  const m = /^vanilla:([A-Za-z0-9_]+)$/.exec(source);
  const inner = m ? `chara/${m[1].toLowerCase()}_a.pac` : source.replace(/\\/g, '/');
  if (!m && !/^chara\/[^/]+\.pac$/i.test(inner)) throw new Error(`${source}: no such file (a source is a .bin, a .pac, chara/<set>_a.pac or vanilla:<set>)`);
  const d = readApf(apf, inner);
  if (!d) throw new Error(`${source}: no ${inner} in ${apf}`);
  const e = packStatus(d, `${apf}:${inner}`);
  return { data: e.data, shown: `${source} (${inner} ${e.name})` };
}

// Every _status.bin of the chara packs of oga2.apf: [{ pack, name, data }].
export function vanillaStatusFiles(apf = DEFAULT_APF) {
  const out = [];
  const fd = fs.openSync(apf, 'r');
  try {
    for (const f of apfListing(apf)) {
      if (!f.path.startsWith('chara/') || !f.path.endsWith('.pac')) continue;
      const d = Buffer.alloc(f.size);
      fs.readSync(fd, d, 0, f.size, f.offset);
      const e = pacEntries(d).filter((x) => x.type === TYPE && x.keys[2] === SLOT).pop();
      if (e) out.push({ pack: f.path, name: e.name, data: entryData(d, e) });
    }
  } finally {
    fs.closeSync(fd);
  }
  return out;
}

// ---- --check ----

const firstDiff = (a, b) => { let i = 0; while (i < Math.min(a.length, b.length) && a[i] === b[i]) i++; return i; };

// r2st.py's census: files in which each of its listed fields is not zero (r2st names, r2st ranges).
const R2ST_CENSUS = [['b09', 0x09, 1], ['b0A', 0x0A, 1], ['b0B', 0x0B, 1], ['b0C', 0x0C, 1], ['branch_0E', 0x0E, 1],
  ['b0F', 0x0F, 1], ['b10', 0x10, 1], ['b11', 0x11, 1], ['b1B_23', 0x1B, 9], ['b32', 0x32, 2], ['b38_3F', 0x38, 8],
  ['tail', 0x11C, 0x44], ['unread_B4', 0xB4, 0x10], ['unread_F6', 0xF6, 0xC], ['unread_2C', 0x2C, 6]];
function census(files) {
  const nz = {};
  for (const { data } of files) {
    for (const [n, o, len] of R2ST_CENSUS) if (data.subarray(o, o + len).some((b) => b !== 0)) nz[n] = (nz[n] ?? 0) + 1;
  }
  return nz;
}

export function check(apf = DEFAULT_APF, log = console.log, dir = null) {
  const files = dir
    ? fs.readdirSync(dir).filter((n) => /status.*\.bin$/i.test(n)).sort().map((n) => ({ pack: dir, name: n, data: fs.readFileSync(path.join(dir, n)) }))
    : vanillaStatusFiles(apf);
  let ok = 0, bad = 0, tomlOk = 0, tomlBad = 0;
  for (const { pack, name, data } of files) {
    const where = `${pack}:${name}`;
    let back;
    try { back = encode(decode(data)); } catch (e) { bad++; log(`FAIL ${where} ${e.message}`); continue; }
    if (back.equals(data)) ok++;
    else { bad++; log(`DIFF ${where} first at ${hex(firstDiff(back, data))}`); }
    let t;
    try { t = fromToml(toToml(decode(data), where), apf); } catch (e) { tomlBad++; log(`TOML FAIL ${where} ${e.message}`); continue; }
    if (t.equals(data)) tomlOk++;
    else { tomlBad++; log(`TOML DIFF ${where} first at ${hex(firstDiff(t, data))}`); }
  }
  const nz = census(files);
  log(`chara-status --check: ${files.length} file(s), identical ${ok}, different ${bad}; through TOML identical ${tomlOk}, different ${tomlBad}`);
  log(`chara-status census (r2st.py names): status ok ${ok} bad ${bad}; non-zero ${JSON.stringify(nz)}`);
  return { files: files.length, ok, bad, tomlOk, tomlBad, census: nz };
}

// ---- --selftest ----

// A status file with every byte a field can hold set (a pattern), reserved ranges zero.
function synthetic() {
  const d = Buffer.alloc(SIZE);
  for (let i = 0; i < SIZE; i++) d[i] = (i * 37 + 11) & 0xFF;
  for (const f of FIELDS) if (f.type === 'zero') d.fill(0, f.offset, f.offset + f.size);
  return d;
}

// Each scalar, list element and pair half edited through the TOML text: exactly its bytes change, and to the value.
function editEveryField(base, label, p) {
  const m = decode(base);
  let edits = 0;
  const tryEdit = (f, idx, half, mutate) => {
    const mm = decode(base);
    const w = WIDTH[f.type];
    let o = f.offset;
    if (idx !== null) o += idx * w * (f.pairs ? 2 : 1) + (half ? w : 0);
    const old = get(base, o, f.type);
    const [lo, hi] = range(f.type);
    let nv = old === hi ? lo : old + 1;
    if (f.type[0] === 's' && nv > 2 ** (w * 8 - 1) - 1) nv = lo;
    mutate(mm, nv);
    const text = toToml(mm, label);
    const out = fromToml(text);
    const changed = [];
    for (let i = 0; i < SIZE; i++) if (out[i] !== base[i]) changed.push(i);
    const want = [];
    for (let i = o; i < o + w; i++) if (out[i] !== base[i]) want.push(i);
    const where = `${label} ${f.name}${idx !== null ? `[${idx}]` : ''}${f.pairs ? `[${half}]` : ''}`;
    if (changed.length === 0) p.push(`${where}: an edit changed no byte`);
    else if (changed.some((i) => i < o || i >= o + w)) p.push(`${where}: an edit changed bytes outside ${hex(o)}-${hex(o + w - 1)} (${changed.map((i) => hex(i)).join(' ')})`);
    else if (get(out, o, f.type) !== nv) p.push(`${where}: written ${get(out, o, f.type)}, not ${nv}`);
    edits++;
  };
  for (const f of FIELDS) {
    if (f.type === 'zero') continue;
    if (f.count === null) { tryEdit(f, null, 0, (mm, v) => { mm[f.name] = v; }); continue; }
    for (let i = 0; i < f.count; i++) {
      if (f.pairs) for (const h of [0, 1]) tryEdit(f, i, h, (mm, v) => { mm[f.name][i][h] = v; });
      else tryEdit(f, i, 0, (mm, v) => { mm[f.name][i] = v; });
    }
  }
  return { edits, m };
}

export function selftest(apf = DEFAULT_APF, log = console.log) {
  const p = [];
  const bases = [['synthetic', synthetic()]];
  if (fs.existsSync(apf)) bases.push(['vanilla:luf_1p', loadSource('vanilla:luf_1p', apf).data]);
  let edits = 0;
  for (const [label, base] of bases) {
    if (!encode(decode(base)).equals(base)) p.push(`${label}: decode / encode is not byte-identical`);
    if (!fromToml(toToml(decode(base), label), apf).equals(base)) p.push(`${label}: the TOML form is not byte-identical`);
    edits += editEveryField(base, label, p).edits;
  }
  // The unused fields are copied (synthetic: every unused byte non-zero and kept through the TOML form).
  const syn = synthetic();
  const sm = decode(syn);
  for (const n of ['unused_00', 'unused_02', 'unused_09', 'unused_0F', 'unused_24', 'unused_B4', 'unused_F6']) {
    const f = BY_NAME.get(n);
    if (!syn.subarray(f.offset, f.offset + f.size).some((b) => b !== 0)) p.push(`synthetic ${n} is zero (the test does not cover it)`);
  }
  // Non-zero reserved bytes are kept (written as zero_<offset>).
  const rz = synthetic();
  rz[0x1B] = 0xAB; rz[0x3F] = 0x01; rz[0x15F] = 0x7F;
  const rt = toToml(decode(rz), 'reserved');
  if (!/^zero_1B = "AB0{16}"/m.test(rt) || !/^zero_38 = /m.test(rt) || !/^zero_11C = /m.test(rt)) p.push('non-zero reserved ranges are not written as zero_<offset>');
  if (!fromToml(rt).equals(rz)) p.push('non-zero reserved ranges do not round trip');
  if (/^zero_/m.test(toToml(sm, 'synthetic'))) p.push('zero reserved ranges are written');
  // `from`, short lists, flag names, booleans.
  if (bases.length > 1) {
    const luf = bases[1][1];
    const t = fromToml('[status]\nfrom = "vanilla:luf_1p"\nmax_hp = 2700\nflags = ["no_water_ringout_loss", 0x1]\nwin_voices = [0x8033]\ncannot_swim = false\n', apf);
    const want = Buffer.from(luf);
    want.writeInt16BE(2700, 4); want.writeUInt16BE(0x11, 6);
    want.writeUInt16BE(0x8033, 0xA0); want.fill(0xFF, 0xA2, 0xAC); want[0xE] = 0;
    if (!t.equals(want)) p.push(`from = vanilla:luf_1p with four fields: first difference at ${hex(firstDiff(t, want))}`);
  }
  const full = toToml(sm, 'synthetic');
  const swap = (key, line) => full.replace(new RegExp(`^${key} = .*$`, 'm'), line);
  const short = fromToml(swap('super_commands', 'super_commands = [0x19]').replace(/^voices = \[[\s\S]*?^\]$/m, 'voices = [[0x9B, 0x9C], 0x9D]'));
  if (short.readInt8(0x13) !== 0x19 || !short.subarray(0x14, 0x19).every((b) => b === 0xFF)) p.push('a short super_commands is not filled with -1');
  if (short.readUInt32BE(0x40) !== 0x009B009C || short.readUInt32BE(0x44) !== 0x009D0000 || !short.subarray(0x48, 0xA0).every((b) => b === 0xFF)) p.push('a short voices list is not filled with [0xFFFF, 0xFFFF] (a number n as [n, 0])');
  // Refusals.
  const refused = [
    ['an unknown key', full.replace('[status]\n', '[status]\nhp = 1\n'), /unknown key hp/],
    ['a missing key', full.replace(/^max_hp = .*\n/m, ''), /max_hp is missing/],
    ['an out-of-range byte', swap('footstep_class', 'footstep_class = 256'), /out of range/],
    ['a long list', swap('run_start_steps', 'run_start_steps = [1, 2, 3]'), /at most 2/],
    ['a short fixed list', swap('run_loop_steps', 'run_loop_steps = [1]'), /exactly 2/],
    ['a cue id as a sound id', swap('win_voices', 'win_voices = ["luffy_win"]'), /is a string/],
    ['an unknown flag name', swap('flags', 'flags = ["swims"]'), /unknown bit name/],
    ['a second table', `${full}[moves]\n`, /unknown table/],
  ];
  for (const [what, text, why] of refused) {
    try { fromToml(text); p.push(`${what} is not refused`); } catch (e) { if (!why.test(e.message)) p.push(`${what}: refused as "${e.message}"`); }
  }
  log(`chara-status --selftest: ${bases.map(([l]) => l).join(' and ')}, ${edits} field edits through the TOML form, ${refused.length} refusals${p.length ? `, ${p.length} problem(s)` : ', all pass'}`);
  return p;
}

// ---- command line ----

function main(argv) {
  const opt = (name) => { const i = argv.indexOf(name); if (i < 0) return null; const v = argv[i + 1]; argv.splice(i, 2); return v; };
  const apf = opt('--apf') ?? DEFAULT_APF;
  const dir = opt('--dir');
  const [cmd, ...rest] = argv;
  if (cmd === '--check' && rest.length === 0) {
    const r = check(apf, console.log, dir);
    return r.bad === 0 && r.tomlBad === 0 && r.ok > 0 ? 0 : 1;
  }
  if (cmd === '--selftest' && rest.length === 0) {
    const problems = selftest(apf);
    for (const q of problems) console.log(`  ${q}`);
    console.log(problems.length ? 'chara-status --selftest: FAIL' : 'chara-status --selftest: pass');
    return problems.length ? 1 : 0;
  }
  if (cmd === '--to-toml' && (rest.length === 1 || rest.length === 2)) {
    const { data, shown } = loadSource(rest[0], apf);
    const text = toToml(decode(data), shown);
    if (rest.length === 1) { process.stdout.write(text); return 0; }
    fs.writeFileSync(rest[1], text);
    console.log(`chara-status: ${rest[1]} written from ${shown}`);
    return 0;
  }
  if (cmd === '--from-toml' && rest.length === 2) {
    const data = fromToml(fs.readFileSync(rest[0], 'utf8'), apf, path.dirname(path.resolve(rest[0])));
    fs.writeFileSync(rest[1], data);
    console.log(`chara-status: ${rest[1]} written (${data.length} bytes)`);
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
    console.error(`chara-status: ${error.message}`);
    code = 1;
  }
  process.exit(code);
}
