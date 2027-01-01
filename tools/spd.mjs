#!/usr/bin/env node
// spd: a support's behaviour file `<code>.spd` (pack entry type 0x28 of support/<code>.pac) as TOML and back.
//   node tools/spd.mjs --check [--apf <oga2.apf>] [--dir <folder>]
//   node tools/spd.mjs --to-toml <source> [<out.toml>] [--apf <oga2.apf>]
//   node tools/spd.mjs --from-toml <in.toml> <out.spd> [--apf <oga2.apf>]
//   node tools/spd.mjs --dump <source> [--apf <oga2.apf>]
//   node tools/spd.mjs --selftest [--apf <oga2.apf>]
//
// <source> is a .spd file, a .pac file (its type 0x28 entry), an archive path of oga2.apf (`support/prl.pac`) or
// `vanilla:<code>` (`vanilla:prl` = support/prl.pac, the registry's support codes); a pack with two .spd entries (`kjg`:
// kjg0.spd, kjg1.spd) needs `#<entry>` (`vanilla:kjg#kjg1`). --apf defaults to data/extract/files/oga2.apf.
//
// A Node port of programs/ModResearch/r10d/spd.py (docs/mod-system-phase9.md L11, step 3); the layout and the readers
// of every field are the vault's entities/support-data. It is an offline modder tool: a mod ships the .spd it writes in
// its support's pack (support/s<id>.pac, or a derived pack of its base); the runtime never runs it (L11, as I15). The
// model is spd.py's (`--dump` prints spd.py --dump's JSON, the same keys and values) and the writer is spd.py's
// canonical one: the offsets at +0x1958 are recomputed (node names, 8 effect records, 8 cues, the attack records, the
// launch entries, then one 0x20-byte name slot per effect node name, a longer name taking the next multiple of 0x20),
// so a parsed file written again is byte-identical and an added record, node or name gets fresh offsets.
//
// --check     parses and writes back every .spd of the support packs of oga2.apf (56 entries of 55 packs, 54 distinct
//             files) and compares byte for byte, and the same through the TOML form; prints spd.py --check-apf's line
//             (`identical 56 different 0`) and the census of the vault page (used states, effect records, cues and
//             attack records over the 54 distinct files and the 56 entries). With --dir, the *.spd files of that folder.
//             Exit 1 on any difference or when no file was read.
// --to-toml   writes the TOML form (to stdout without <out.toml>); --from-toml writes the .spd back from it.
// --dump      spd.py --dump's JSON of the parsed file.
// --selftest  the unit checks (no disc needed; with the disc also on vanilla:prl and vanilla:abt): every field, list
//             element and sub-record field edited in the `from` form changes exactly its bytes, and a sample through the
//             whole TOML form; an added attack record, an added state, an added launch entry, an added node and a
//             37-character effect node name; `from` alone; the layout limits and the other refusals.
//
// TOML form. [spd] holds the header (+0x00-+0x3F) and tail (+0x1940-+0x1957) fields, `nodes` (the node names, their
// count +0x1958), `attack_records` (the number of [[attack]] rows: the block size sets it, not hit_attack_count +0x0C)
// and `launch_entries` (+0x08, the number of [[launch]] rows). Rows: [[state]] (the 8 blocks from +0x40; each with the
// arrays `transitions` (4 slots), `steps` (8), `reactions` (8, one per step), `effect_cmds` (6), `cue_cmds` (6) of inline
// tables), [[effect]] (8 slots), [[cue]] (8 slots), [[attack]] (open; the item / _param.bin layout with the names of
// docs/mod-system-design.md 12.2.3 hits.toml), [[launch]] (open). Names are spd.py's but for the attack records.
//   - A row is slot `row = <n>` (default: the row before + 1, the first 0); `from = <n>` starts it from a copy of row n as
//     it stands. An inline-table element i of a state array is slot i; `{}` leaves a slot as it is.
//   - `from = "<source>"` in [spd] (a file path is relative to the TOML's folder) takes every field, row and slot not
//     given from that file, so a support's TOML lists only what it changes; without it every visible [spd] field is
//     required and rows start from zeros (a new state's `b0e` is its step_count, as in every vanilla block).
//   - Counts not given (state_count, effect_count, cue_count; a state's transition_count, step_count, effect_cmd_count,
//     cue_cmd_count) are the base's raised to cover the rows and slots written; attack_records / launch_entries not given
//     are the base's list length raised the same way (an added row goes at the end: a gap is refused).
//   - The layout limits are refusals: 8 states, 4 transitions, 8 steps and reactions, 6 effect and 6 cue commands per
//     state, 8 effect records, 8 cues, node names below 0x20 bytes. A `node` of an effect needs anchor 2, 4 or 5 and a
//     row below effect_count (`node = ""` removes it).
//   - Hit types are numbers: a string (a `status` registry id) is refused; extended hit types in a support's attack
//     records come with phase 9 step 9. Sound ids are numbers of the support's bank (a string is refused).
//   - Run-time fields (`rt_*`, 0 in every file) and reserved bytes (pad*, b0a, b0b, b11, pad18, the transition b0, effect
//     rt_links / f14 / pad2e / pad54, cue rt_links / pad10 / pad28 / pad2e) are written only when not zero; `*s` fields
//     are hex strings.
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { apfListing, pacEntries, entryData } from './fsm.mjs';
import { parseToml, FormatError } from './objreg.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const DEFAULT_APF = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
export const TYPE = 0x28;   // pack entry type (StageUnpac::UnpackPlayerCommonData 8012A51C)

const USAGE = [
  'node tools/spd.mjs --check [--apf <oga2.apf>] [--dir <folder>]',
  'node tools/spd.mjs --to-toml <source> [<out.toml>] [--apf <oga2.apf>]',
  'node tools/spd.mjs --from-toml <in.toml> <out.spd> [--apf <oga2.apf>]',
  'node tools/spd.mjs --dump <source> [--apf <oga2.apf>]',
  'node tools/spd.mjs --selftest [--apf <oga2.apf>]',
];

const assert = (ok, why) => { if (!ok) throw new FormatError(why); };
const hex = (v, w = 0) => `0x${(v >>> 0).toString(16).toUpperCase().padStart(w, '0')}`;

// ---- spd.py's layout: (offset, name, struct format); every byte of the fixed parts has a name ----

const HEAD = [[0x00, 'h00', 'H'], [0x02, 'support_id', 'B'], [0x03, 'move_class', 'B'], [0x04, 'attack_mode', 'B'],
  [0x05, 'state_count', 'B'], [0x06, 'rt_state', 'B'], [0x07, 'rt_prev_state', 'B'], [0x08, 'launch_count', 'B'],
  [0x09, 'rt_step', 'B'], [0x0A, 'effect_count', 'B'], [0x0B, 'cue_count', 'B'], [0x0C, 'hit_attack_count', 'B'],
  [0x0D, 'event_cue', 'b'], [0x0E, 'rt_step_total', 'B'], [0x0F, 'rt_anim_mode', 'B'], [0x10, 'sound_word', 'I'],
  [0x14, 'rt_sound_word2', 'I'], [0x18, 'rt_18', 'f'], [0x1C, 'timer', 'f'], [0x20, 'rt_list_head', 'I'],
  [0x24, 'rt_list_next', 'I'], [0x28, 'rt_marker', 'H'], [0x2A, 'rt_marker2', 'H'], [0x2C, 'range', 'f'],
  [0x30, 'power', 'f'], [0x34, 'hp_drain', 'f'], [0x38, 'rt_flags', 'I'], [0x3C, 'rt_counter', 'I']];
const TAIL = [[0x1940, 'f1940', 'f'], [0x1944, 'move_speed', 'f'], [0x1948, 'turn_rate', 'f'], [0x194C, 'leap_height', 'f'],
  [0x1950, 'f1950', 'f'], [0x1954, 'rt_work', 'I']];
const STATE = [[0x00, 'flags', 'I'], [0x04, 'flags2', 'H'], [0x06, 'b06', 'B'], [0x07, 'need_obj_state', 'B'],
  [0x08, 'anim_once', 'B'], [0x09, 'transition_count', 'B'], [0x0A, 'b0a', 'B'], [0x0B, 'b0b', 'B'],
  [0x0C, 'slot_wait_count', 'B'], [0x0D, 'step_count', 'B'], [0x0E, 'b0e', 'B'], [0x0F, 'effect_cmd_count', 'B'],
  [0x10, 'cue_cmd_count', 'B'], [0x11, 'b11', '3s'], [0x14, 'start_delay', 'f'], [0x18, 'pad18', '24s']];
const TRANS = [[0, 'b0', 'B'], [1, 'flags', 'B'], [2, 'cond', 'B'], [3, 'target', 'B']];
const STEP = [[0x0, 'delay', 'f'], [0x4, 'duration', 'f'], [0x8, 'kind', 'B'], [0x9, 'attack', 'B'], [0xA, 'node', 'b'],
  [0xB, 'effect', 'b'], [0xC, 'pad0c', 'I']];
const REACT = [[0x00, 'kind', 'B'], [0x01, 'pad01', '7s'], [0x08, 'delay', 'f'], [0x0C, 'duration', 'f'],
  [0x10, 'velocity', '3f'], [0x1C, 'accel', '3f']];
const CMD = [[0x00, 'action', 'H'], [0x02, 'trigger', 'H'], [0x04, 'flags', 'H'], [0x06, 'index', 'H'], [0x08, 'delay', 'f'],
  [0x0C, 'duration', 'f'], [0x10, 'pad10', '8s']];
const EFFECT = [[0x00, 'rt_links', '8s'], [0x08, 'flags', 'I'], [0x0C, 'cls', 'B'], [0x0D, 'b0d', 'B'], [0x0E, 'anchor', 'B'],
  [0x0F, 'b0f', 'B'], [0x10, 'bank', 'h'], [0x12, 'index', 'h'], [0x14, 'f14', '5f'], [0x2C, 'slot', 'h'],
  [0x2E, 'pad2e', 'H'], [0x30, 'offset', '3f'], [0x3C, 'angle', 'f'], [0x40, 'scale', 'f'], [0x44, 'f44', 'f'],
  [0x48, 'f48', 'f'], [0x4C, 'model_a', 'f'], [0x50, 'model_b', 'f'], [0x54, 'pad54', '8s']];  // +0x28 = node name
const CUE = [[0x00, 'rt_links', '8s'], [0x08, 'flags', 'I'], [0x0C, 'mode', 'H'], [0x0E, 'sound', 'H'], [0x10, 'pad10', '12s'],
  [0x1C, 'delay', 'f'], [0x20, 'duration', 'f'], [0x24, 'interval', 'f'], [0x28, 'pad28', 'I'], [0x2C, 'slot', 'h'],
  [0x2E, 'pad2e', 'H']];
const ATTACK = [[0x00, 'cls', 'I'], [0x04, 'reaction', 'I'], [0x08, 'hit_type', 'I'], [0x0C, 'w0c', 'I'], [0x10, 'damage', 'h'],
  [0x12, 'rest', '62s']];
const LAUNCH = [[0x00, 'velocity', '3f'], [0x0C, 'accel', '3f'], [0x18, 'f18', 'f']];
// The attack record with the names of design 12.2.3 hits.toml (vault references/moveset-files "_param.bin").
const ATTACK_NAMED = [[0x00, 'class', 'I'], [0x04, 'reaction', 'I'], [0x08, 'hit_type', 'I'], [0x0C, 'flags', 'I'],
  [0x10, 'power', 'h'], [0x12, 'hit_stun', 'B'], [0x13, 'guard_stun', 'B'], [0x14, 'knockback', '3f'],
  [0x20, 'contact_effect', 'I'], [0x24, 'attack_no', 'I'], [0x28, 'parts', '6i'], [0x40, 'ext_flags', 'I'],
  [0x44, 'unused_44', 'i'], [0x48, 'reaction_time', 'I'], [0x4C, 'flags2', 'I']];
export const NSTATE = 8, NEFF = 8, NCUE = 8, NTRANS = 4, NSTEP = 8, NCMD = 6;
const STATE0 = 0x40, STATESZ = 0x320, EFFSZ = 0x5C, CUESZ = 0x30, ATKSZ = 0x50, LAUNCHSZ = 0x1C, NAMESZ = 0x20;
const SUB = { transitions: [0x30, 4, TRANS, NTRANS], steps: [0x40, 0x10, STEP, NSTEP], reactions: [0xC0, 0x28, REACT, NSTEP],
  effect_cmds: [0x200, 0x18, CMD, NCMD], cue_cmds: [0x290, 0x18, CMD, NCMD] };
const NODE_ANCHORS = new Set([2, 4, 5]);   // SupportData::RelocatePointers 80124694 relocates effect +0x28 for these

const WIDTH = { H: 2, h: 2, B: 1, b: 1, I: 4, i: 4, f: 4, s: 1 };
const FMT = new Map();
function fmt(f) {
  let r = FMT.get(f);
  if (r) return r;
  const m = /^(\d*)([HhBbIifs])$/.exec(f);
  const n = m[1] ? Number(m[1]) : 1, c = m[2];
  r = { n, c, size: WIDTH[c] * n, list: c !== 's' && n > 1 };
  FMT.set(f, r);
  return r;
}
const RANGE = { H: [0, 0xFFFF], h: [-0x8000, 0x7FFF], B: [0, 0xFF], b: [-0x80, 0x7F], I: [0, 0xFFFFFFFF], i: [-0x80000000, 0x7FFFFFFF] };
function get1(d, o, c) {
  switch (c) {
    case 'H': return d.readUInt16BE(o);
    case 'h': return d.readInt16BE(o);
    case 'B': return d[o];
    case 'b': return d.readInt8(o);
    case 'I': return d.readUInt32BE(o);
    case 'i': return d.readInt32BE(o);
    default: return d.readFloatBE(o);
  }
}
function put1(d, o, c, v, what) {
  if (c === 'f') {
    assert(typeof v === 'number', `${what} must be a number`);
    assert(!Number.isFinite(v) || Math.abs(v) <= 3.4028234663852886e38, `${what} = ${v} does not fit a float`);
    d.writeFloatBE(v, o);
    return;
  }
  assert(Number.isInteger(v), `${what} must be an integer`);
  const [lo, hi] = RANGE[c];
  assert(v >= lo && v <= hi, `${what} = ${v} is out of range ${lo}..${hi}`);
  const w = WIDTH[c], u = v < 0 ? v + 2 ** (w * 8) : v;
  if (w === 1) d[o] = u; else if (w === 2) d.writeUInt16BE(u, o); else d.writeUInt32BE(u, o);
}
// spd.py _rd / _wr: 's' fields are lowercase hex strings, counted formats lists.
function rd(d, base, spec) {
  const r = {};
  for (const [o, n, f] of spec) {
    const { n: cnt, c } = fmt(f);
    if (c === 's') { r[n] = d.toString('hex', base + o, base + o + cnt); continue; }
    const v = [];
    for (let i = 0; i < cnt; i++) v.push(get1(d, base + o + i * WIDTH[c], c));
    r[n] = cnt === 1 ? v[0] : v;
  }
  return r;
}
function wr(b, base, spec, r, where = '') {
  for (const [o, n, f] of spec) {
    const { n: cnt, c } = fmt(f);
    const v = r[n], what = `${where}${n}`;
    assert(v !== undefined, `${what} is missing`);
    if (c === 's') {
      assert(typeof v === 'string' && /^([0-9A-Fa-f]{2})*$/.test(v) && v.length === 2 * cnt, `${what} is ${cnt} bytes of hex`);
      Buffer.from(v, 'hex').copy(b, base + o);
      continue;
    }
    const list = cnt === 1 ? [v] : v;
    assert(Array.isArray(list) && list.length === cnt, `${what} has ${cnt} values`);
    list.forEach((x, i) => put1(b, base + o + i * WIDTH[c], c, x, cnt === 1 ? what : `${what}[${i}]`));
  }
}
function cname(d, off) {
  assert(off < d.length, `the file is ${d.length} bytes (${hex(d.length)}) but a node name starts at ${hex(off)}: the .spd is truncated`);
  const z = d.indexOf(0, off);
  assert(z >= 0, `the node name at ${hex(off)} runs to the end of the file (${d.length} bytes) without its terminating 0: the .spd is truncated`);
  return d.toString('latin1', off, z);
}

// ---- parse / write (spd.py parse / write) ----

export function parse(d) {
  assert(Buffer.isBuffer(d) && d.length >= 0x1974, `a .spd is at least 0x1974 bytes, not ${d?.length}`);
  const s = { ...rd(d, 0, HEAD), ...rd(d, 0, TAIL) };
  const [nn, t1, t2, ef, cu, at, la] = [0, 1, 2, 3, 4, 5, 6].map((i) => d.readUInt32BE(0x1958 + 4 * i));
  assert(t1 === 0x1974 && t2 === t1 + 4 * nn && ef === t2 + 0x20 * nn && cu === ef + 0x2E0 && at === cu + 0x180,
    `the offset table at 0x1958 does not match the layout (${nn} nodes: node table ${hex(t1)}, names ${hex(t2)}, effects ${hex(ef)}, ` +
    `cues ${hex(cu)}, attacks ${hex(at)}); not a .spd, or a damaged one`);
  assert(la >= at, `the launch entries start at ${hex(la)}, before the attack records at ${hex(at)}; a damaged .spd`);
  assert(la <= d.length && at <= d.length, `the file is ${d.length} bytes (${hex(d.length)}) but its attack records start at ${hex(at)} and its ` +
    `launch entries at ${hex(la)}: the .spd is truncated`);
  assert(d.subarray(t1, t2).every((x) => x === 0), 'node pointer table not 0');
  s.nodes = [];
  for (let i = 0; i < nn; i++) s.nodes.push(cname(d, t2 + 0x20 * i));
  s.states = [];
  for (let k = 0; k < NSTATE; k++) {
    const b = STATE0 + STATESZ * k;
    const st = rd(d, b, STATE);
    for (const [key, [off, size, spec, count]] of Object.entries(SUB)) {
      st[key] = [];
      for (let i = 0; i < count; i++) st[key].push(rd(d, b + off + size * i, spec));
    }
    s.states.push(st);
  }
  s.effects = [];
  for (let k = 0; k < NEFF; k++) {
    const e = rd(d, ef + EFFSZ * k, EFFECT);
    const no = d.readUInt32BE(ef + EFFSZ * k + 0x28);
    if (k < d[0xA] && NODE_ANCHORS.has(d[ef + EFFSZ * k + 0xE])) e.node = no === 0 ? null : cname(d, no);
    else { assert(no === 0, 'node offset in a record without a node anchor'); e.node = null; }
    s.effects.push(e);
  }
  s.cues = [];
  for (let k = 0; k < NCUE; k++) s.cues.push(rd(d, cu + CUESZ * k, CUE));
  assert((la - at) % ATKSZ === 0, 'attack block is not a multiple of 0x50');
  s.attacks = [];
  for (let k = 0; k < (la - at) / ATKSZ; k++) s.attacks.push(rd(d, at + ATKSZ * k, ATTACK));
  assert(la + LAUNCHSZ * d[8] <= d.length, `the file is ${d.length} bytes (${hex(d.length)}) but its ${d[8]} launch entries end at ${hex(la + LAUNCHSZ * d[8])}: the .spd is truncated`);
  s.launch = [];
  for (let k = 0; k < d[8]; k++) s.launch.push(rd(d, la + LAUNCHSZ * k, LAUNCH));
  // The node names follow the launch entries, one slot each (the layout write() produces), so the file ends at the last slot.
  const end = la + LAUNCHSZ * d[8] + s.effects.reduce((a, e) => a + (e.node === null ? 0 : slotOf(e.node)), 0);
  assert(d.length >= end, `the file is ${d.length} bytes (${hex(d.length)}) but its node names end at ${hex(end)}: the .spd is truncated`);
  return s;
}

const slotOf = (name) => (Math.floor(Buffer.byteLength(name, 'latin1') / NAMESZ) + 1) * NAMESZ;
export function offsets(s) {
  const nn = s.nodes.length, t1 = 0x1974, t2 = t1 + 4 * nn, ef = t2 + 0x20 * nn, cu = ef + 0x2E0, at = cu + 0x180;
  const la = at + ATKSZ * s.attacks.length, nm = la + LAUNCHSZ * s.launch.length;
  return { nn, t1, t2, ef, cu, at, la, nm };
}

export function write(s) {
  const { nn, t1, t2, ef, cu, at, la, nm } = offsets(s);
  const names = s.effects.filter((e) => e.node !== null && e.node !== undefined).map((e) => e.node);
  const b = Buffer.alloc(nm + names.reduce((a, n) => a + slotOf(n), 0));
  wr(b, 0, HEAD, s); wr(b, 0, TAIL, s);
  [nn, t1, t2, ef, cu, at, la].forEach((v, i) => b.writeUInt32BE(v, 0x1958 + 4 * i));
  s.nodes.forEach((n, i) => {
    assert(typeof n === 'string' && Buffer.byteLength(n, 'latin1') < 0x20, `node name ${JSON.stringify(n)} is 0x20 bytes or longer`);
    b.write(n, t2 + 0x20 * i, 'latin1');
  });
  assert(s.states.length === NSTATE && s.effects.length === NEFF && s.cues.length === NCUE, 'a .spd has 8 states, 8 effect records and 8 cues');
  s.states.forEach((st, k) => {
    const o = STATE0 + STATESZ * k;
    wr(b, o, STATE, st, `state ${k} `);
    for (const [key, [off, size, spec, count]] of Object.entries(SUB)) {
      assert(Array.isArray(st[key]) && st[key].length === count, `state ${k} ${key} has ${count} slots`);
      st[key].forEach((x, i) => wr(b, o + off + size * i, spec, x, `state ${k} ${key}[${i}] `));
    }
  });
  let p = nm;
  s.effects.forEach((e, k) => {
    wr(b, ef + EFFSZ * k, EFFECT, e, `effect ${k} `);
    if (e.node !== null && e.node !== undefined) {
      b.write(e.node, p, 'latin1');
      b.writeUInt32BE(p, ef + EFFSZ * k + 0x28);
      p += slotOf(e.node);
    }
  });
  s.cues.forEach((c, k) => wr(b, cu + CUESZ * k, CUE, c, `cue ${k} `));
  s.attacks.forEach((a, k) => wr(b, at + ATKSZ * k, ATTACK, a, `attack ${k} `));
  s.launch.forEach((l, k) => wr(b, la + LAUNCHSZ * k, LAUNCH, l, `launch ${k} `));
  return b;
}

// ---- the TOML form ----

// TOML display of a field: hidden fields are written only when not zero; hex / dec picks the integer form.
const HIDDEN = new Set(['h00', 'rt_state', 'rt_prev_state', 'rt_step', 'rt_step_total', 'rt_anim_mode', 'rt_sound_word2',
  'rt_18', 'rt_list_head', 'rt_list_next', 'rt_marker', 'rt_marker2', 'rt_flags', 'rt_counter', 'rt_work',
  'state.b0a', 'state.b0b', 'state.b11', 'state.pad18', 'transitions.b0', 'steps.pad0c', 'reactions.pad01',
  'effect_cmds.pad10', 'cue_cmds.pad10', 'effect.rt_links', 'effect.f14', 'effect.pad2e', 'effect.pad54',
  'cue.rt_links', 'cue.pad10', 'cue.pad28', 'cue.pad2e']);
const HEX = new Set(['support_id', 'sound_word', 'rt_sound_word2', 'rt_list_head', 'rt_list_next', 'rt_flags', 'rt_work',
  'state.flags', 'state.flags2', 'effect.flags', 'effect.bank', 'effect.index', 'cue.flags', 'cue.sound',
  'attack.class', 'attack.reaction', 'attack.hit_type', 'attack.flags', 'attack.contact_effect', 'attack.attack_no',
  'attack.ext_flags', 'attack.reaction_time', 'attack.flags2', 'effect_cmds.flags', 'cue_cmds.flags']);
const NOTES = {
  support_id: '+0x02 support id (OnCreate, Init, SpawnActionObject, GetModelIndex)',
  move_class: '+0x03 0 / 5 runner, 1 leap, 2-4 stationary (Support::Update 8011DAD4)',
  attack_mode: '+0x04 UpdateAction for classes 2-4: 3 / 7 attack, 4 attack and spawn, 0-2 / 5 / 6 spawn, 8+ nothing',
  state_count: '+0x05 the [[state]] rows used (ChooseNextAction 80122E10)',
  effect_count: '+0x0A the [[effect]] rows used (StageObjEffect::LoadRecordTable)',
  cue_count: '+0x0B the [[cue]] rows used (StageObjSe::AddCues)',
  hit_attack_count: "+0x0C attack records of the support's own hit (OnCreate SetExtraData)",
  event_cue: '+0x0D cue started on an object event, -1 none (OnObjectEvent 8011CDA8)',
  sound_word: "+0x10 packed sound word group << 23 | fx_base of the pack's bank (type record +0xA0)",
  timer: '+0x1C timer (StageObj::SetTimer188 when not 0)',
  range: '+0x2C range (ChooseNextAction conditions 5 / 6, ApplyActionReaction kind 9)',
  power: '+0x30 attack power (Init: x GetStatEffectFactor(owner, 4))',
  hp_drain: '+0x34 HP drain per frame (Support::Update 8011DCEC)',
  f1940: '+0x1940 no reader found',
  move_speed: '+0x1944 move speed (Init, UpdateMoveSpeed 801216E8)',
  turn_rate: '+0x1948 turn rate (StageObj::TurnToward factor)',
  leap_height: '+0x194C leap height (UpdateLeapType 8011F99C)',
  f1950: '+0x1950 no reader found',
  'state.flags': '+0x00 1 next 1, 2 run steps, 4 no children, 8 attack + rand % 3, 0x10 no default, 0x20 boosted only, 0x40 slot free, 0x80 no animation',
  'state.flags2': '+0x04 0x20 object state must equal need_obj_state',
  'state.b06': '+0x06 no reader found',
  'state.need_obj_state': '+0x07 object state needed (flags2 0x20)',
  'state.anim_once': '+0x08 1 wait for the motion to end; SetAnim argument',
  'state.transition_count': '+0x09 transitions used (4 slots)',
  'state.slot_wait_count': '+0x0C action-object slots to wait for (flags 0x40)',
  'state.step_count': '+0x0D steps used (8 slots)',
  'state.b0e': '+0x0E no reader found (step_count in every vanilla block)',
  'state.effect_cmd_count': '+0x0F effect commands used (6 slots)',
  'state.cue_cmd_count': '+0x10 sound-cue commands used (6 slots)',
  'state.start_delay': '+0x14 start delay (Stage::AddTimer when not 0)',
  transitions: '+0x30 { flags: 1 disabled, 2 skip the object-state test; cond 0-8 (ChooseNextAction); target state }',
  steps: '+0x40 { kind 0-2 attack, 5 reaction only, 3 / 4 / 6-9 spawn; attack record; node -1 none; effect: < 0x20 trigger-2 command, >= 0x20 object type }',
  reactions: '+0xC0 { kind (ApplyActionReaction 8011C578); delay, duration; velocity, accel x / y / z }',
  effect_cmds: '+0x200 { action 7 SetupSpawnObjectSlot; trigger 0 enter, 1 / 5 events, 2-4 spawn slots; flags 2 / 4 / 8; index = effect slot }',
  cue_cmds: '+0x290 { trigger 0 enter, 4 spawned object; flags 2 stop on leaving; index = cue slot }',
  'attack.class': '+0x00 damage scale group (0xF-0x11 support scale)',
  'attack.hit_type': '+0x08 hit type (ApplyStatusEffect 8003B178; vault entities/status-effects)',
  'attack.power': '+0x10 base damage (ComputeDamage 80054D0C)',
  'attack.parts': '+0x28 body parts carrying the volume, ends at the first negative',
  'effect.anchor': '+0x0E anchor; 2, 4, 5 take a node name',
  'cue.sound': "+0x0E sound id of the support's bank",
};

function floatText(v) {
  if (Number.isNaN(v)) return 'nan';
  if (v === Infinity) return 'inf';
  if (v === -Infinity) return '-inf';
  if (Object.is(v, -0)) return '-0.0';
  const s = String(v);
  return /[.e]/.test(s) ? s : `${s}.0`;
}
function valueText(key, f, v) {
  const { c, n } = fmt(f);
  if (c === 's') return `"${v.toUpperCase()}"`;
  const one = (x) => {
    if (c === 'f') return floatText(x);
    if (HEX.has(key) && x >= 0) return hex(x, WIDTH[c] * 2);
    return String(x);
  };
  return n === 1 ? one(v) : `[${v.map(one).join(', ')}]`;
}
function isZero(f, v) {
  const { c, n } = fmt(f);
  if (c === 's') return /^0*$/.test(v);
  const list = n === 1 ? [v] : v;
  return list.every((x) => Object.is(x, 0));
}
const shown = (key, f, v) => !HIDDEN.has(key) || !isZero(f, v);
const blank = (spec) => { const b = Buffer.alloc(Math.max(...spec.map(([o, , f]) => o + fmt(f).size))); return rd(b, 0, spec); };
const inlineTable = (kind, spec, x) => `{ ${spec.filter(([, n, f]) => shown(`${kind}.${n}`, f, x[n])).map(([, n, f]) => `${n} = ${valueText(`${kind}.${n}`, f, x[n])}`).join(', ')} }`;
const zeroRecord = (spec, x) => spec.every(([, n, f]) => isZero(f, x[n]));

// Attack records: spd.py's {cls, reaction, hit_type, w0c, damage, rest} <-> the named fields.
function attackNamed(a) { const b = Buffer.alloc(ATKSZ); wr(b, 0, ATTACK, a); return rd(b, 0, ATTACK_NAMED); }
function attackModel(named) { const b = Buffer.alloc(ATKSZ); wr(b, 0, ATTACK_NAMED, named); return rd(b, 0, ATTACK); }

// Slots written: up to the count, and past it while a slot is not zero (no vanilla file has one).
function usedSlots(list, count, isEmpty) {
  let n = Math.min(count, list.length);
  for (let i = list.length - 1; i >= n; i--) if (!isEmpty(list[i])) { n = i + 1; break; }
  return n;
}

export function toToml(s, label = '') {
  const o = [`# spd: ${label || 'a .spd'} (tools/spd.mjs --from-toml writes it back).`,
    '# Layout and readers: vault entities/support-data; names: programs/ModResearch/r10d/spd.py (attacks: design 12.2.3 hits.toml).',
    '[spd]'];
  for (const [, n, f] of [...HEAD, ...TAIL]) {
    if (n === 'launch_count' || !shown(n, f, s[n])) continue;
    o.push(`${n} = ${valueText(n, f, s[n])}${NOTES[n] ? `  # ${NOTES[n]}` : ''}`);
  }
  o.push(`nodes = [${s.nodes.map((x) => JSON.stringify(x)).join(', ')}]  # +0x1958 count, +0x1960 names (StageObj::GetNodeByName)`);
  o.push(`attack_records = ${s.attacks.length}  # the [[attack]] rows (+0x196C; the block size sets their number, not hit_attack_count)`);
  o.push(`launch_entries = ${s.launch.length}  # +0x08, the [[launch]] rows (entry 0 the support's, entry a + 1 attack a's spawned objects)`);
  const nStates = usedSlots(s.states, s.state_count, (st) => zeroRecord(STATE, st) && Object.entries(SUB).every(([k, [, , spec]]) => st[k].every((x) => zeroRecord(spec, x))));
  for (let k = 0; k < nStates; k++) {
    const st = s.states[k];
    o.push('', `[[state]]  # ${k} (+${hex(STATE0 + STATESZ * k, 4)})`);
    for (const [, n, f] of STATE) {
      const key = `state.${n}`;
      if (shown(key, f, st[n])) o.push(`${n} = ${valueText(key, f, st[n])}${k === 0 && NOTES[key] ? `  # ${NOTES[key]}` : ''}`);
    }
    for (const [key, [, , spec]] of Object.entries(SUB)) {
      const count = key === 'transitions' ? st.transition_count : key === 'effect_cmds' ? st.effect_cmd_count : key === 'cue_cmds' ? st.cue_cmd_count : st.step_count;
      const used = usedSlots(st[key], count, (x) => zeroRecord(spec, x));
      const note = k === 0 ? `  # ${NOTES[key]}` : '';
      if (!used) { o.push(`${key} = []${note}`); continue; }
      o.push(`${key} = [${note}`);
      for (let i = 0; i < used; i++) o.push(`  ${inlineTable(key, spec, st[key][i])},`);
      o.push(']');
    }
  }
  const nEff = usedSlots(s.effects, s.effect_count, (e) => zeroRecord(EFFECT, e) && e.node === null);
  for (let k = 0; k < nEff; k++) {
    const e = s.effects[k];
    o.push('', `[[effect]]  # ${k} (the .obj_reg effect record, vault references/stage-setup-files)`);
    for (const [, n, f] of EFFECT) {
      const key = `effect.${n}`;
      if (shown(key, f, e[n])) o.push(`${n} = ${valueText(key, f, e[n])}${k === 0 && NOTES[key] ? `  # ${NOTES[key]}` : ''}`);
    }
    if (e.node !== null) o.push(`node = ${JSON.stringify(e.node)}  # +0x28 node name (anchor 2, 4, 5)`);
  }
  const nCue = usedSlots(s.cues, s.cue_count, (c) => zeroRecord(CUE, c));
  for (let k = 0; k < nCue; k++) {
    const c = s.cues[k];
    o.push('', `[[cue]]  # ${k} (the .obj_reg sound cue)`);
    for (const [, n, f] of CUE) {
      const key = `cue.${n}`;
      if (shown(key, f, c[n])) o.push(`${n} = ${valueText(key, f, c[n])}${k === 0 && NOTES[key] ? `  # ${NOTES[key]}` : ''}`);
    }
  }
  s.attacks.forEach((a, k) => {
    const x = attackNamed(a);
    o.push('', `[[attack]]  # ${k}${k >= s.hit_attack_count ? ' (past hit_attack_count: spawned objects only)' : ''}`);
    for (const [, n, f] of ATTACK_NAMED) {
      const key = `attack.${n}`;
      o.push(`${n} = ${valueText(key, f, x[n])}${k === 0 && NOTES[key] ? `  # ${NOTES[key]}` : ''}`);
    }
  });
  s.launch.forEach((l, k) => {
    o.push('', `[[launch]]  # ${k}`);
    for (const [, n, f] of LAUNCH) o.push(`${n} = ${valueText(`launch.${n}`, f, l[n])}`);
  });
  return `${o.join('\n')}\n`;
}

// One TOML value into the model field (key `kind.name` for messages and hints).
function fieldValue(kind, name, f, v, where, old) {
  const { c, n } = fmt(f);
  if (typeof v === 'string' && c !== 's') {
    if (kind === 'attack' && name === 'hit_type') {
      throw new FormatError(`${where}: hit_type ${JSON.stringify(v)} is a string; a .spd attack record takes a hit type number ` +
        '(a status registry id as a hit type of a support comes with phase 9 step 9, docs/mod-system-phase9.md)');
    }
    if (name === 'sound' || name === 'sound_word') {
      throw new FormatError(`${where}: ${name} ${JSON.stringify(v)} is a string; sound ids are numbers of the support's bank (vault references/musyx-banks)`);
    }
    throw new FormatError(`${where}: ${name} ${JSON.stringify(v)} is a string, not a number`);
  }
  if (c === 's') {
    assert(typeof v === 'string', `${where}: ${name} is a hex string of ${n} bytes`);
    const h = v.replace(/\s+/g, '').toLowerCase();
    assert(/^([0-9a-f]{2})*$/.test(h) && h.length === 2 * n, `${where}: ${name} is a hex string of ${n} bytes`);
    return h;
  }
  const one = (x, w) => {
    if (typeof x === 'boolean' && c === 'B') x = x ? 1 : 0;
    if (c === 'f') {
      assert(typeof x === 'number', `${w} must be a number`);
      return x;
    }
    assert(Number.isInteger(x), `${w} must be an integer`);
    const [lo, hi] = RANGE[c];
    assert(x >= lo && x <= hi, `${w} = ${x} is out of range ${lo}..${hi}`);
    return x;
  };
  if (n === 1) return one(v, `${where}: ${name}`);
  assert(Array.isArray(v), `${where}: ${name} is an array of ${n}`);
  if (kind === 'attack' && name === 'parts') {
    assert(v.length <= n, `${where}: parts has ${v.length} entries, at most ${n}`);
    const list = [...v];
    while (list.length < n) list.push(-1);
    return list.map((x, i) => one(x, `${where}: parts[${i}]`));
  }
  assert(v.length === n, `${where}: ${name} has ${n} values, not ${v.length}`);
  return v.map((x, i) => {
    const y = one(x, `${where}: ${name}[${i}]`);
    return Number.isNaN(y) && old && Number.isNaN(old[i]) ? old[i] : y;
  });
}

const clone = (x) => structuredClone(x);
const PARSED = new WeakMap();
const KNOWN_ROOT = new Set(['spd', 'state', 'effect', 'cue', 'attack', 'launch']);
const EXTRA_SPD = new Set(['from', 'nodes', 'attack_records', 'launch_entries']);
const SPD_FIELDS = [...HEAD, ...TAIL].filter(([, n]) => n !== 'launch_count');
const COUNT_OF = { transitions: 'transition_count', steps: 'step_count', reactions: 'step_count', effect_cmds: 'effect_cmd_count', cue_cmds: 'cue_cmd_count' };
const LIMIT_TEXT = { state: `${NSTATE} states`, effect: `${NEFF} effect records`, cue: `${NCUE} cues`,
  transitions: `${NTRANS} transitions per state`, steps: `${NSTEP} steps per state`, reactions: `${NSTEP} reactions per state`,
  effect_cmds: `${NCMD} effect commands per state`, cue_cmds: `${NCMD} sound-cue commands per state` };

function zeroState() {
  const st = blank(STATE);
  for (const [key, [, , spec, count]] of Object.entries(SUB)) st[key] = Array.from({ length: count }, () => blank(spec));
  return st;
}
function zeroEffect() { const e = blank(EFFECT); e.node = null; return e; }
const zeroAttack = () => blank(ATTACK);
const zeroLaunch = () => blank(LAUNCH);

// Rows of one kind: [[state]] etc. -> edits of `list` (slots) in place; returns the highest slot written + 1.
function applyRows(kind, rows, list, { fixed, limit, fresh, edit }) {
  if (rows === undefined) return 0;
  assert(Array.isArray(rows), `${kind} must be an array of tables ([[${kind}]])`);
  let next = 0, top = 0;
  const seen = new Set();
  rows.forEach((t, j) => {
    const where = `[[${kind}]] ${j}`;
    assert(t && typeof t === 'object' && !Array.isArray(t), `${where} is not a table`);
    const row = t.row ?? next;
    assert(Number.isInteger(row) && row >= 0, `${where}: row must be a slot number`);
    if (fixed) assert(row < limit, `${where}: row ${row} is past the layout limit (${LIMIT_TEXT[kind]})`);
    else assert(row <= list.length, `${where}: row ${row} leaves a gap (the list has ${list.length} rows; an added row goes at the end)`);
    assert(!seen.has(row), `${where}: row ${row} is given twice`);
    seen.add(row);
    let wasFresh = false;
    if (row === list.length) { list.push(fresh()); wasFresh = true; }
    if ('from' in t) {
      assert(Number.isInteger(t.from) && t.from >= 0 && t.from < list.length, `${where}: from must name a row (0-${list.length - 1})`);
      list[row] = clone(list[t.from]);
      wasFresh = false;
    }
    edit(list[row], t, `${where} (row ${row})`, wasFresh);
    next = row + 1;
    top = Math.max(top, row + 1);
  });
  return top;
}

function editFields(kind, spec, rec, t, where, skip = new Set()) {
  for (const k of Object.keys(t)) {
    if (skip.has(k)) continue;
    assert(spec.some(([, n]) => n === k), `${where}: unknown key ${k}`);
  }
  for (const [, n, f] of spec) if (n in t) rec[n] = fieldValue(kind, n, f, t[n], where, rec[n]);
}

// The TOML text -> the model. opts: { apf, dir, load(source) -> Buffer } (load replaces loadSource, for tests).
export function fromTomlModel(text, opts = {}) {
  const apf = opts.apf ?? DEFAULT_APF, dir = opts.dir ?? null;
  const doc = parseToml(text);
  for (const k of Object.keys(doc)) assert(KNOWN_ROOT.has(k), `unknown table [${k}] (a .spd TOML has [spd], [[state]], [[effect]], [[cue]], [[attack]] and [[launch]])`);
  const t = doc.spd;
  assert(t && typeof t === 'object' && !Array.isArray(t), 'the TOML has no [spd] table');
  for (const k of Object.keys(t)) {
    if (k === 'launch_count') throw new FormatError('launch_count is the number of [[launch]] rows: give launch_entries, or the rows');
    assert(EXTRA_SPD.has(k) || SPD_FIELDS.some(([, n]) => n === k), `unknown key ${k} in [spd]`);
  }
  let base = null;
  if (t.from !== undefined) {
    assert(typeof t.from === 'string', 'from is a source string ("vanilla:<code>", a .spd or a .pac)');
    let from = t.from;
    if (!opts.load && dir && !/^vanilla:|^support\//i.test(from) && !path.isAbsolute(from.split('#')[0])) from = path.resolve(dir, from);
    const d = opts.load ? opts.load(from) : loadSource(from, apf).data;
    base = PARSED.get(d) ?? parse(d);
    if (opts.load) PARSED.set(d, base);   // the selftest's bases are loaded once and never changed
  }
  const s = base ? clone(base) : {
    nodes: [], states: Array.from({ length: NSTATE }, zeroState), effects: Array.from({ length: NEFF }, zeroEffect),
    cues: Array.from({ length: NCUE }, () => blank(CUE)), attacks: [], launch: [],
  };
  // [spd] fields (counts later).
  for (const [, n, f] of SPD_FIELDS) {
    if (n in t) { s[n] = fieldValue('spd', n, f, t[n], '[spd]', s[n]); continue; }
    if (base) continue;
    if (HIDDEN.has(n) || ['state_count', 'effect_count', 'cue_count'].includes(n)) { s[n] = 0; continue; }
    throw new FormatError(`${n} is missing in [spd] (give it, or from = "<source>")`);
  }
  if ('nodes' in t) {
    assert(Array.isArray(t.nodes) && t.nodes.every((x) => typeof x === 'string'), 'nodes is an array of strings');
    for (const x of t.nodes) assert(Buffer.byteLength(x, 'latin1') < 0x20, `node name ${JSON.stringify(x)} is 0x20 bytes or longer (the layout limit: 0x20-byte slots)`);
    s.nodes = [...t.nodes];
  }
  // [[state]]
  const stateTop = applyRows('state', doc.state, s.states, {
    fixed: true, limit: NSTATE, fresh: zeroState,
    edit: (st, r, where, wasFresh) => {
      const freshSlot = wasFresh || (zeroRecord(STATE, st) && Object.entries(SUB).every(([k, [, , spec]]) => st[k].every((x) => zeroRecord(spec, x))) && !('from' in r));
      editFields('state', STATE, st, r, where, new Set(['row', 'from', ...Object.keys(SUB)]));
      const tops = {};
      for (const [key, [, , spec, count]] of Object.entries(SUB)) {
        if (!(key in r)) continue;
        const v = r[key];
        assert(Array.isArray(v), `${where}: ${key} is an array of inline tables`);
        assert(v.length <= count, `${where}: ${key} has ${v.length} entries, past the layout limit (${LIMIT_TEXT[key]})`);
        v.forEach((x, i) => {
          assert(x && typeof x === 'object' && !Array.isArray(x), `${where}: ${key}[${i}] is not an inline table`);
          editFields(key, spec, st[key][i], x, `${where} ${key}[${i}]`);
          if (Object.keys(x).length) tops[COUNT_OF[key]] = Math.max(tops[COUNT_OF[key]] ?? 0, i + 1);
        });
      }
      for (const [cnt, top] of Object.entries(tops)) if (!(cnt in r)) st[cnt] = Math.max(st[cnt], top);
      for (const [key, [, , , count]] of Object.entries(SUB)) {
        assert(st[COUNT_OF[key]] <= count, `${where}: ${COUNT_OF[key]} = ${st[COUNT_OF[key]]} is past the layout limit (${LIMIT_TEXT[key]})`);
      }
      if (freshSlot && !('b0e' in r)) st.b0e = st.step_count;
    },
  });
  // [[effect]], [[cue]]
  const effTop = applyRows('effect', doc.effect, s.effects, {
    fixed: true, limit: NEFF, fresh: zeroEffect,
    edit: (e, r, where) => {
      editFields('effect', EFFECT, e, r, where, new Set(['row', 'from', 'node']));
      if ('node' in r) {
        assert(typeof r.node === 'string', `${where}: node is a string ("" for none)`);
        e.node = r.node === '' ? null : r.node;
      }
    },
  });
  const cueTop = applyRows('cue', doc.cue, s.cues, {
    fixed: true, limit: NCUE, fresh: () => blank(CUE),
    edit: (c, r, where) => editFields('cue', CUE, c, r, where, new Set(['row', 'from'])),
  });
  // [[attack]], [[launch]] (open lists)
  const named = s.attacks.map(attackNamed);
  const atkTop = applyRows('attack', doc.attack, named, {
    fixed: false, fresh: () => attackNamed(zeroAttack()),
    edit: (a, r, where) => editFields('attack', ATTACK_NAMED, a, r, where, new Set(['row', 'from'])),
  });
  const lTop = applyRows('launch', doc.launch, s.launch, {
    fixed: false, fresh: zeroLaunch,
    edit: (l, r, where) => editFields('launch', LAUNCH, l, r, where, new Set(['row', 'from'])),
  });
  const resize = (list, key, top, zero) => {
    if (!(key in t)) return;
    const n = t[key];
    assert(Number.isInteger(n) && n >= 0, `${key} must be a count`);
    assert(n >= top, `${key} = ${n} but rows up to ${top - 1} are given`);
    list.length = Math.min(list.length, n);
    while (list.length < n) list.push(zero());
  };
  resize(named, 'attack_records', atkTop, () => attackNamed(zeroAttack()));
  resize(s.launch, 'launch_entries', lTop, zeroLaunch);
  assert(s.launch.length <= 0xFF, `${s.launch.length} launch entries, at most 255 (+0x08 is a byte)`);
  s.attacks = named.map(attackModel);
  s.launch_count = s.launch.length;
  // Counts: given, or the base's raised to the rows written.
  const count = (key, top, limit, what) => {
    if (!(key in t)) s[key] = Math.max(s[key], top);
    assert(s[key] <= limit, `${key} = ${s[key]} is past the layout limit (${what})`);
  };
  count('state_count', stateTop, NSTATE, LIMIT_TEXT.state);
  count('effect_count', effTop, NEFF, LIMIT_TEXT.effect);
  count('cue_count', cueTop, NCUE, LIMIT_TEXT.cue);
  s.effects.forEach((e, k) => {
    if (e.node === null) return;
    assert(NODE_ANCHORS.has(e.anchor), `effect ${k} has node ${JSON.stringify(e.node)} but anchor ${e.anchor} (a node needs anchor 2, 4 or 5; node = "" removes it)`);
    assert(k < s.effect_count, `effect ${k} has node ${JSON.stringify(e.node)} but effect_count is ${s.effect_count} (a node needs a used row)`);
  });
  // spd.py's key order (for --dump).
  const out = {};
  for (const [, n] of [...HEAD, ...TAIL]) out[n] = s[n];
  for (const k of ['nodes', 'states', 'effects', 'cues', 'attacks', 'launch']) out[k] = s[k];
  return out;
}
export const fromToml = (text, opts = {}) => write(fromTomlModel(text, opts));

// ---- sources ----

// The .spd entry of a .pac buffer (type 0x28; `want` names it when the pack has two).
export function packSpd(d, label, want = null) {
  const es = pacEntries(d).filter((x) => x.type === TYPE);
  if (!es.length) throw new Error(`${label} has no type 0x28 entry (.spd)`);
  let e;
  if (want) {
    const w = want.toLowerCase().replace(/\.spd$/, '');
    e = es.find((x) => x.name.replace(/\.spd$/, '') === w);
    if (!e) throw new Error(`${label} has no .spd entry ${want} (it has ${es.map((x) => x.name).join(', ')})`);
  } else {
    if (es.length > 1) throw new Error(`${label} has ${es.length} .spd entries (${es.map((x) => x.name).join(', ')}): name one with #<entry>`);
    e = es[0];
  }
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
  let src = source, want = null;
  const h = source.lastIndexOf('#');
  if (h > 0) { src = source.slice(0, h); want = source.slice(h + 1); }
  if (fs.existsSync(src) && fs.statSync(src).isFile()) {
    const d = fs.readFileSync(src);
    if (src.toLowerCase().endsWith('.pac')) { const e = packSpd(d, src, want); return { data: e.data, shown: `${src} ${e.name}` }; }
    if (want) throw new Error(`${source}: #<entry> names an entry of a .pac`);
    return { data: d, shown: src };
  }
  const m = /^vanilla:([A-Za-z0-9_]+)$/.exec(src);
  const inner = m ? `support/${m[1].toLowerCase()}.pac` : src.replace(/\\/g, '/');
  if (!m && !/^support\/[^/]+\.pac$/i.test(inner)) throw new Error(`${source}: no such file (a source is a .spd, a .pac, support/<code>.pac or vanilla:<code>, with #<entry> for a pack of two)`);
  const d = readApf(apf, inner);
  if (!d) throw new Error(`${source}: no ${inner} in ${apf}`);
  const e = packSpd(d, `${apf}:${inner}`, want);
  return { data: e.data, shown: `${source} (${inner} ${e.name})` };
}

// Every .spd of the support packs of oga2.apf: [{ pack, name, data }] (56 entries; kjg0.spd is in kjg.pac and kjgs.pac).
export function vanillaSpdFiles(apf = DEFAULT_APF) {
  const out = [];
  const fd = fs.openSync(apf, 'r');
  try {
    for (const f of apfListing(apf)) {
      if (!f.path.startsWith('support/') || !f.path.endsWith('.pac')) continue;
      const d = Buffer.alloc(f.size);
      fs.readSync(fd, d, 0, f.size, f.offset);
      for (const e of pacEntries(d)) if (e.type === TYPE) out.push({ pack: f.path, name: e.name, data: entryData(d, e) });
    }
  } finally {
    fs.closeSync(fd);
  }
  return out;
}

// ---- --check ----

const firstDiff = (a, b) => { let i = 0; while (i < Math.min(a.length, b.length) && a[i] === b[i]) i++; return i; };

// The census of the vault page: used states, effect records, cues and attack records.
function censusOf(files) {
  const c = { files: files.length, states: 0, effects: 0, cues: 0, attacks: 0 };
  for (const { data } of files) {
    const s = parse(data);
    c.states += s.state_count; c.effects += s.effect_count; c.cues += s.cue_count; c.attacks += s.attacks.length;
  }
  return c;
}
export function census(files) {
  const distinct = new Map();
  for (const f of files) {
    const h = crypto.createHash('sha1').update(f.data).digest('hex');
    if (!distinct.has(h)) distinct.set(h, f);
  }
  return { entries: censusOf(files), distinct: censusOf([...distinct.values()]) };
}
const censusText = (c) => `${c.files} files: states ${c.states}, effects ${c.effects}, cues ${c.cues}, attacks ${c.attacks}`;

export function check(apf = DEFAULT_APF, log = console.log, dir = null) {
  const files = dir
    ? fs.readdirSync(dir).filter((n) => /\.spd$/i.test(n)).sort().map((n) => ({ pack: dir, name: n, data: fs.readFileSync(path.join(dir, n)) }))
    : vanillaSpdFiles(apf);
  let ok = 0, bad = 0, tomlOk = 0, tomlBad = 0;
  const good = [];
  for (const f of files) {
    const where = `${f.pack}:${f.name}`;
    let s, back;
    try { s = parse(f.data); back = write(s); } catch (e) { bad++; log(`REJECT ${where} ${e.message}`); continue; }
    if (back.equals(f.data)) { ok++; good.push(f); } else { bad++; log(`DIFF ${where} len ${hex(f.data.length)}/${hex(back.length)} first diff ${hex(firstDiff(back, f.data))}`); }
    let t;
    try { t = fromToml(toToml(s, where), { apf }); } catch (e) { tomlBad++; log(`TOML FAIL ${where} ${e.message}`); continue; }
    if (t.equals(f.data)) tomlOk++;
    else { tomlBad++; log(`TOML DIFF ${where} first at ${hex(firstDiff(t, f.data))}`); }
  }
  const c = census(good);
  log(`spd --check: ${files.length} file(s), identical ${ok}, different ${bad}; through TOML identical ${tomlOk}, different ${tomlBad}`);
  log(`spd census: spd.py --check-apf "identical ${ok} different ${bad}"; distinct ${censusText(c.distinct)}; entries ${censusText(c.entries)}`);
  return { files: files.length, ok, bad, tomlOk, tomlBad, census: c };
}

// ---- --selftest ----

// A .spd with every field of every slot set (a pattern, valid counts and anchors, three effect node names, one of 37
// characters), pads and run-time fields included, so each byte of the fixed parts is covered by an edit.
function synthetic() {
  let seed = 7;
  const next = () => { seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF; return seed; };
  const fill = (spec) => {
    const r = {};
    for (const [, n, f] of spec) {
      const { c, n: cnt } = fmt(f);
      if (c === 's') { r[n] = Buffer.from(Array.from({ length: cnt }, () => (next() & 0xFF) | 1)).toString('hex'); continue; }
      const one = () => {
        if (c === 'f') return Math.fround(((next() % 4000) - 1000) / 16 + 0.25);
        const [lo, hi] = RANGE[c];
        return lo + (next() % Math.min(hi - lo + 1, 0x7FFFFFFF));
      };
      r[n] = cnt === 1 ? one() : Array.from({ length: cnt }, one);
    }
    return r;
  };
  const s = { ...fill(HEAD), ...fill(TAIL) };
  Object.assign(s, { state_count: NSTATE, effect_count: NEFF, cue_count: NCUE, hit_attack_count: 3 });
  s.nodes = ['RHand_Plam', 'Body_Chest'];
  s.states = Array.from({ length: NSTATE }, () => {
    const st = fill(STATE);
    for (const [key, [, , spec, count]] of Object.entries(SUB)) st[key] = Array.from({ length: count }, () => fill(spec));
    Object.assign(st, { transition_count: NTRANS, step_count: NSTEP, effect_cmd_count: NCMD, cue_cmd_count: NCMD });
    return st;
  });
  s.effects = Array.from({ length: NEFF }, (_, k) => {
    const e = fill(EFFECT);
    e.anchor = [2, 4, 5, 2, 0, 1, 3, 6][k];
    e.node = ['Head_End', 'Mucus_Main', 'A_node_name_of_thirty_seven_chars_xx', null][k] ?? null;
    return e;
  });
  s.cues = Array.from({ length: NCUE }, () => fill(CUE));
  s.attacks = Array.from({ length: 5 }, () => fill(ATTACK));
  s.launch = Array.from({ length: 3 }, () => fill(LAUNCH));
  s.launch_count = 3;
  const out = {};
  for (const [, n] of [...HEAD, ...TAIL]) out[n] = s[n];
  for (const k of ['nodes', 'states', 'effects', 'cues', 'attacks', 'launch']) out[k] = s[k];
  return write(out);
}

// A new value for an edit: an integer +1 (wrapping in its range), a float changed, hex first byte + 1.
function bump(c, v) {
  if (c === 's') return ((parseInt(v.slice(0, 2), 16) + 1) & 0xFF).toString(16).padStart(2, '0') + v.slice(2);
  if (c === 'f') { let nv = Math.fround(v === 0 ? 1.5 : v * 1.25 + 0.5); if (nv === v) nv = Math.fround(v + 2); return nv; }
  const [lo, hi] = RANGE[c];
  return v >= hi ? lo : v + 1;
}

// Every field of `s` (the parsed base) as an edit: { toml, lo, hi, label, check(out) } in the `from` form.
function editsOf(_base, fromLine, stateRowsOnly = null) {
  const s = parse(_base);
  const { ef, cu, at, la } = offsets(s);
  const edits = [];
  const add = (label, lo, size, toml, c, value) => edits.push({ label, lo, hi: lo + size, toml: `[spd]\n${fromLine}\n${toml}`, c, value });
  const vt = (key, f, v) => valueText(key.startsWith('spd.') ? key.slice(4) : key, f, v);
  const each = (spec, rec, base, kind, mk, label) => {
    for (const [o, n, f] of spec) {
      const { c, n: cnt, size } = fmt(f);
      if (kind === 'spd' && n === 'launch_count') continue;
      if (cnt === 1 || c === 's') {
        let nv = bump(c, rec[n]);
        if (kind === 'effect' && n === 'anchor' && rec.node !== null) nv = rec[n] === 2 ? 4 : rec[n] === 4 ? 5 : 2;
        add(`${label}.${n}`, base + o, size, mk(`${n} = ${vt(`${kind}.${n}`, f, nv)}`), c, { o: base + o, c, v: nv });
      } else {
        for (let i = 0; i < cnt; i++) {
          const list = [...rec[n]];
          list[i] = bump(c, list[i]);
          add(`${label}.${n}[${i}]`, base + o + i * WIDTH[c], WIDTH[c], mk(`${n} = ${vt(`${kind}.${n}`, f, list)}`), c, { o: base + o + i * WIDTH[c], c, v: list[i] });
        }
      }
    }
  };
  // [spd] fields; counts move within their limits.
  each([...HEAD, ...TAIL], s, 0, 'spd', (l) => l, 'spd');
  for (const e of edits) {
    const key = e.label.slice(4);
    const lim = { state_count: NSTATE, effect_count: NEFF, cue_count: NCUE }[key];
    if (lim === undefined) continue;
    const old = s[key], nv = old < lim ? old + 1 : old - 1;
    e.toml = `[spd]\n${fromLine}\n${key} = ${nv}`;
    e.value = { o: e.lo, c: 'B', v: nv };
    // Lowering effect_count below a row with a node is a refusal, not an edit.
    e.skip = key === 'effect_count' && nv < old && s.effects.slice(nv).some((x) => x.node !== null);
  }
  // Node names: the last character of each changed (same length, so only the name bytes move).
  const { t2 } = offsets(s);
  s.nodes.forEach((n, i) => {
    if (!n.length) return;
    const nn = [...s.nodes];
    nn[i] = n.slice(0, -1) + (n.endsWith('Z') ? 'Y' : 'Z');
    edits.push({ label: `spd.nodes[${i}]`, lo: t2 + NAMESZ * i, hi: t2 + NAMESZ * i + n.length,
      toml: `[spd]\n${fromLine}\nnodes = [${nn.map((x) => JSON.stringify(x)).join(', ')}]`, value: { c: 'name', v: nn[i] } });
  });
  // States: the fields, then each slot of each array.
  const stateRows = usedSlots(s.states, s.state_count, () => true);
  for (let k = 0; k < Math.max(stateRows, 1); k++) {
    if (stateRowsOnly && !stateRowsOnly.includes(k)) continue;
    const st = s.states[k], b = STATE0 + STATESZ * k;
    const mk = (l) => `[[state]]\nrow = ${k}\n${l}`;
    const start = edits.length;
    each(STATE, st, b, 'state', mk, `state ${k}`);
    for (const e of edits.slice(start)) {
      const key = e.label.split('.').pop();
      const lim = { transition_count: NTRANS, step_count: NSTEP, effect_cmd_count: NCMD, cue_cmd_count: NCMD }[key];
      if (lim === undefined) continue;
      const nv = st[key] < lim ? st[key] + 1 : st[key] - 1;
      e.toml = `[spd]\n${fromLine}\n${mk(`${key} = ${nv}`)}`;
      e.value = { o: e.lo, c: 'B', v: nv };
    }
    for (const [key, [off, size, spec, count]] of Object.entries(SUB)) {
      const used = Math.max(usedSlots(st[key], st[COUNT_OF[key]], () => true), 0);
      for (let i = 0; i < Math.min(used, count); i++) {
        const lead = '{}, '.repeat(i);
        each(spec, st[key][i], b + off + size * i, key, (l) => mk(`${key} = [${lead}{ ${l} }]`), `state ${k} ${key}[${i}]`);
      }
    }
  }
  // Effects, cues, attacks, launch entries.
  for (let k = 0; k < usedSlots(s.effects, s.effect_count, () => true); k++) {
    const e = s.effects[k];
    each(EFFECT, e, ef + EFFSZ * k, 'effect', (l) => `[[effect]]\nrow = ${k}\n${l}`, `effect ${k}`);
    if (e.node !== null && e.node.length) {
      const at0 = _base.readUInt32BE(ef + EFFSZ * k + 0x28), nv = e.node.slice(0, -1) + (e.node.endsWith('Z') ? 'Y' : 'Z');
      edits.push({ label: `effect ${k}.node`, lo: at0, hi: at0 + e.node.length, toml: `[spd]\n${fromLine}\n[[effect]]\nrow = ${k}\nnode = ${JSON.stringify(nv)}`, value: { c: 'name', v: nv } });
    }
  }
  for (let k = 0; k < usedSlots(s.cues, s.cue_count, () => true); k++) each(CUE, s.cues[k], cu + CUESZ * k, 'cue', (l) => `[[cue]]\nrow = ${k}\n${l}`, `cue ${k}`);
  s.attacks.forEach((a, k) => each(ATTACK_NAMED, attackNamed(a), at + ATKSZ * k, 'attack', (l) => `[[attack]]\nrow = ${k}\n${l}`, `attack ${k}`));
  s.launch.forEach((l0, k) => each(LAUNCH, l0, la + LAUNCHSZ * k, 'launch', (l) => `[[launch]]\nrow = ${k}\n${l}`, `launch ${k}`));
  return edits.filter((e) => !e.skip);
}

const WHOLE = /^(spd\.|state 0\.|state 0 \w+\[0\]\.|effect 0\.|cue 0\.|attack 0\.|launch 0\.)/;
function runEdit(base, e, opts, p) {
  let out;
  try { out = fromToml(e.toml, opts); } catch (err) { p.push(`${e.label}: ${err.message}`); return null; }
  if (out.length !== base.length) { p.push(`${e.label}: the file is ${hex(out.length)} bytes, not ${hex(base.length)}`); return null; }
  const changed = [];
  for (let i = 0; i < out.length; i++) if (out[i] !== base[i]) changed.push(i);
  if (!changed.length) p.push(`${e.label}: an edit changed no byte`);
  else if (changed.some((i) => i < e.lo || i >= e.hi)) p.push(`${e.label}: changed bytes outside ${hex(e.lo)}-${hex(e.hi - 1)} (${changed.slice(0, 6).map((i) => hex(i)).join(' ')})`);
  else if (e.value.c === 'name') { if (out.toString('latin1', e.lo, e.hi) !== e.value.v) p.push(`${e.label}: written ${out.toString('latin1', e.lo, e.hi)}`); }
  else if (e.value.c === 's') { if (out.toString('hex', e.lo, e.hi) !== e.value.v) p.push(`${e.label}: written ${out.toString('hex', e.lo, e.hi)}`); }
  else if (get1(out, e.value.o, e.value.c) !== e.value.v) p.push(`${e.label}: written ${get1(out, e.value.o, e.value.c)}, not ${e.value.v}`);
  return out;
}

// `base` with `ins` inserted at `at`: the offset words `words` and the effect name offsets (the names end the file)
// move by its length.
function shifted(base, at, ins, words) {
  const out = Buffer.concat([base.subarray(0, at), ins, base.subarray(at)]);
  for (const w of words) out.writeUInt32BE(base.readUInt32BE(w) + ins.length, w);
  const s = parse(base), { ef } = offsets(s);
  s.effects.forEach((e, k) => { if (e.node !== null) out.writeUInt32BE(base.readUInt32BE(ef + EFFSZ * k + 0x28) + ins.length, ef + EFFSZ * k + 0x28); });
  return out;
}

export function selftest(apf = DEFAULT_APF, log = console.log, keep = null) {
  const p = [];
  const syn = synthetic();
  const bases = [['synthetic', syn]];
  if (fs.existsSync(apf)) for (const code of ['prl', 'abt']) bases.push([`vanilla:${code}`, loadSource(`vanilla:${code}`, apf).data]);
  const files = new Map(bases);
  const opts = { apf, load: (src) => { const d = files.get(src) ?? loadSource(src, apf).data; return d; } };
  let edits = 0, full = 0;
  for (const [label, base] of bases) {
    const s = parse(base);
    if (!write(s).equals(base)) p.push(`${label}: parse / write is not byte-identical`);
    if (!fromToml(toToml(s, label), opts).equals(base)) p.push(`${label}: the TOML form is not byte-identical`);
    if (!fromToml(`[spd]\nfrom = "${label}"\n`, opts).equals(base)) p.push(`${label}: from alone is not byte-identical`);
    // The synthetic file: states 0 and 7 (the first and the last block; the others are the same code 0x320 bytes on).
    for (const e of editsOf(base, `from = "${label}"`, label === 'synthetic' ? [0, NSTATE - 1] : null)) {
      const out = runEdit(base, e, opts, p);
      edits++;
      // A sample of the same edits through the whole TOML form (no from): every field of the header, the nodes and row /
      // slot 0 of each kind; the edited file's TOML writes it back.
      if (!out || !WHOLE.test(e.label)) continue;
      if (!fromToml(toToml(parse(out), e.label)).equals(out)) p.push(`${e.label}: the whole TOML form of the edited file is not byte-identical`);
      full++;
    }
    if (keep) keep.push([`${label.replace(/\W/g, '_')}.spd`, base]);
  }
  // Structural edits on the disc's prl (without the disc on the synthetic file cut to 5 states, blocks 5-7 zero).
  if (!files.has('vanilla:prl')) {
    const m = parse(syn);
    m.state_count = 5;
    for (let k = 5; k < NSTATE; k++) m.states[k] = zeroState();
    files.set('synthetic-5', write(m));
  }
  const label = files.has('vanilla:prl') ? 'vanilla:prl' : 'synthetic-5';
  const base = files.get(label), s = parse(base), o = offsets(s);
  const from = `[spd]\nfrom = "${label}"\n`;
  const structural = [];
  // An added attack record: record 0 with hit type 3, inserted at the end of the attack block.
  {
    const rec = Buffer.from(base.subarray(o.at, o.at + ATKSZ));
    rec.writeUInt32BE(3, 8);
    const want = shifted(base, o.la, rec, [0x1970]);
    const got = fromToml(`${from}[[attack]]\nrow = ${s.attacks.length}\nfrom = 0\nhit_type = 3\n`, opts);
    if (!got.equals(want)) p.push(`an added attack record: first difference at ${hex(firstDiff(got, want))}`);
    structural.push(['added_attack.spd', got]);
  }
  // An added state: a copy of state 0 in the next slot (state_count raised by one, nothing else changed).
  if (s.state_count < NSTATE) {
    const want = Buffer.from(base);
    want[5] = s.state_count + 1;
    base.copy(want, STATE0 + STATESZ * s.state_count, STATE0, STATE0 + STATESZ);
    const got = fromToml(`${from}[[state]]\nrow = ${s.state_count}\nfrom = 0\n`, opts);
    if (!got.equals(want)) p.push(`an added state: first difference at ${hex(firstDiff(got, want))}`);
    structural.push(['added_state.spd', got]);
    // A state row that is new (no from): zero but its own fields, b0e = step_count, transition_count from its slots.
    const fresh = parse(fromToml(`${from}[[state]]\nrow = ${s.state_count}\nflags = 2\nsteps = [{ kind = 5, duration = 1.0 }, { kind = 1 }]\ntransitions = [{ target = 1 }]\n`, opts));
    const st = fresh.states[s.state_count];
    if (fresh.state_count !== s.state_count + 1 || st.flags !== 2 || st.step_count !== 2 || st.b0e !== 2 || st.transition_count !== 1 || st.transitions[0].target !== 1 || st.steps[0].duration !== 1) {
      p.push(`a new state row: state_count ${fresh.state_count}, flags ${st.flags}, steps ${st.step_count}, b0e ${st.b0e}, transitions ${st.transition_count}`);
    }
  } else p.push(`${label} has 8 states: no added-state test`);
  // An added launch entry (+0x08 raised, 0x1C bytes inserted before the names).
  {
    const ins = Buffer.alloc(LAUNCHSZ);
    ins.writeFloatBE(2.5, 4);
    const want = shifted(base, o.nm, ins, []);
    want[8] = s.launch.length + 1;
    const got = fromToml(`${from}[[launch]]\nrow = ${s.launch.length}\nvelocity = [0.0, 2.5, 0.0]\n`, opts);
    if (!got.equals(want)) p.push(`an added launch entry: first difference at ${hex(firstDiff(got, want))}`);
  }
  // spd.py's own test: an added attack record, an added node and a 37-character effect node name reparse to the same bytes.
  {
    const anchorRow = s.effects.findIndex((e, k) => k < s.effect_count && NODE_ANCHORS.has(e.anchor));
    const row = anchorRow >= 0 ? anchorRow : 0;
    const extra = anchorRow >= 0 ? '' : 'anchor = 2\n';
    const text = `[spd]\nfrom = "${label}"\nnodes = [${[...s.nodes, 'LHand_Plam'].map((x) => JSON.stringify(x)).join(', ')}]\n` +
      `${anchorRow >= 0 || s.effect_count > 0 ? '' : 'effect_count = 1\n'}[[effect]]\nrow = ${row}\n${extra}node = "An_effect_node_name_of_37_characters_"\n` +
      `[[attack]]\nrow = ${s.attacks.length}\nfrom = 0\n`;
    const got = fromToml(text, opts);
    const m = parse(got);
    if (!write(m).equals(got)) p.push('an added node, attack and 37-character name: not byte-identical when parsed and written again');
    if (m.nodes.length !== s.nodes.length + 1 || m.effects[row].node !== 'An_effect_node_name_of_37_characters_' || m.attacks.length !== s.attacks.length + 1) p.push('an added node, attack and 37-character name: the parsed file lacks them');
    const { nm } = offsets(m);
    if (got.length !== nm + m.effects.filter((e) => e.node !== null).reduce((a, e) => a + slotOf(e.node), 0)) p.push('the names do not end the file');
    if (m.effects[row].node.length === 37 && got.readUInt32BE(offsets(m).ef + EFFSZ * row + 0x28) + 0x40 > got.length) p.push('the 37-character name has no 0x40-byte slot');
    structural.push(['added_node_attack_name.spd', got]);
    // node = "" removes it (the name slot goes, the offset is 0).
    const gone = parse(fromToml(`${text}\n`.replace(/node = "An_[^"]*"/, 'node = ""'), opts));
    if (gone.effects[row].node !== null) p.push('node = "" does not remove the node');
  }
  // Pads and run-time fields: not written when zero (the disc's files), written and kept when not (synthetic).
  if (files.has('vanilla:prl')) {
    const t = toToml(s, label);
    if (/^(rt_|h00|pad|b0a|b0b|b11)/m.test(t) || /(rt_links|pad\w+|f14|b0) = /.test(t)) p.push('zero pads or run-time fields are written in the TOML form');
  }
  if (!/^rt_flags = /m.test(toToml(parse(syn), 'synthetic')) || !/pad10 = "/.test(toToml(parse(syn), 'synthetic'))) p.push('non-zero pads or run-time fields are not written');
  // Refusals.
  const v = `[spd]\nfrom = "${label}"\n`;
  const refused = [
    ['a ninth state', `${v}[[state]]\nrow = 8\nflags = 1\n`, /past the layout limit \(8 states\)/],
    ['state_count 9', `${v}state_count = 9\n`, /past the layout limit \(8 states\)/],
    ['a fifth transition', `${v}[[state]]\nrow = 0\ntransitions = [{}, {}, {}, {}, { cond = 1 }]\n`, /layout limit \(4 transitions/],
    ['a ninth step', `${v}[[state]]\nrow = 0\nsteps = [${'{}, '.repeat(8)}{ kind = 1 }]\n`, /layout limit \(8 steps/],
    ['a seventh effect command', `${v}[[state]]\nrow = 0\neffect_cmds = [${'{}, '.repeat(6)}{ action = 7 }]\n`, /layout limit \(6 effect commands/],
    ['a seventh cue command', `${v}[[state]]\nrow = 0\ncue_cmds = [${'{}, '.repeat(6)}{ trigger = 0 }]\n`, /layout limit \(6 sound-cue commands/],
    ['step_count 9', `${v}[[state]]\nrow = 0\nstep_count = 9\n`, /past the layout limit \(8 steps/],
    ['a ninth effect record', `${v}[[effect]]\nrow = 8\ncls = 1\n`, /past the layout limit \(8 effect records\)/],
    ['a ninth cue', `${v}[[cue]]\nrow = 8\nmode = 1\n`, /past the layout limit \(8 cues\)/],
    ['a status string id as a hit type', `${v}[[attack]]\nrow = 0\nhit_type = "status-add:soaked"\n`, /is a string.*phase 9 step 9/],
    ['a cue id as a sound id', `${v}[[cue]]\nrow = 0\nsound = "prl_laugh"\n`, /is a string; sound ids are numbers/],
    ['a long node name', `${v}nodes = ["A_node_name_of_thirty_two_chars_"]\n`, /0x20 bytes or longer/],
    ['a node on anchor 0', `${v}effect_count = 1\n[[effect]]\nrow = 0\nanchor = 0\nnode = "Head_End"\n`, /needs anchor 2, 4 or 5/],
    ['an unknown key', `${v}speed = 1.0\n`, /unknown key speed/],
    ['an unknown row key', `${v}[[state]]\nrow = 0\nwait = 1\n`, /unknown key wait/],
    ['an unknown table', `${v}[moves]\n`, /unknown table/],
    ['a missing field without from', '[spd]\nsupport_id = 1\n', /is missing in \[spd\]/],
    ['launch_count', `${v}launch_count = 3\n`, /launch_count is the number of \[\[launch\]\] rows/],
    ['a gap in the attack list', `${v}[[attack]]\nrow = ${s.attacks.length + 1}\n`, /leaves a gap/],
    ['a row given twice', `${v}[[cue]]\nrow = 0\n[[cue]]\nrow = 0\n`, /given twice/],
    ['an out-of-range byte', `${v}move_class = 256\n`, /out of range/],
  ];
  for (const [what, text, why] of refused) {
    try { fromToml(text, opts); p.push(`${what} is not refused`); } catch (e) { if (!why.test(e.message)) p.push(`${what}: refused as "${e.message}"`); }
  }
  // Damaged .spd files: every cut of the base and a broken offset table are refused with a message that says so.
  // vanilla:abt carries node names after its launch entries: every cut inside that block must be refused as truncated too.
  const cutBases = [[label, base], ...(files.has('vanilla:abt') ? [['vanilla:abt', files.get('vanilla:abt')]] : [])];
  const cutsOf = (b) => { const o = offsets(parse(b)); const c = [0, 100, 0x1974 - 1, 0x1974 + 0x10, Math.floor((0x1974 + b.length) / 2), b.length - 0x40, b.length - 1];
    for (let n = o.nm; n < b.length; n += 7) c.push(n);
    return c; };
  let cuts = 0;
  for (const [cl, cb] of cutBases) for (const n of cutsOf(cb)) {
    cuts++;
    try { parse(Buffer.from(cb.subarray(0, n))); p.push(`${cl} cut at ${n} bytes is not refused`); }
    catch (e) { if (!/at least 0x1974|truncated/.test(e.message)) p.push(`${cl} cut at ${n} bytes: refused as "${e.message}"`); }
  }
  { const bad = Buffer.from(base); bad.writeUInt32BE(0x1975, 0x1958 + 4);
    try { parse(bad); p.push('a broken offset table is not refused'); }
    catch (e) { if (!/offset table at 0x1958 does not match/.test(e.message)) p.push(`a broken offset table: refused as "${e.message}"`); } }
  if (keep) keep.push(...structural);
  log(`spd --selftest: ${bases.map(([l]) => l).join(', ')}; ${edits} field edits in the from form, ${full} through the whole TOML form, ` +
    `added attack / state / launch entry / node and 37-character name, ${refused.length} refusals, ${cuts} truncated files and a broken offset table${p.length ? `, ${p.length} problem(s)` : ', all pass'}`);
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
    for (const q of problems.slice(0, 40)) console.log(`  ${q}`);
    if (problems.length > 40) console.log(`  ... ${problems.length - 40} more`);
    console.log(problems.length ? 'spd --selftest: FAIL' : 'spd --selftest: pass');
    return problems.length ? 1 : 0;
  }
  if (cmd === '--dump' && rest.length === 1) {
    process.stdout.write(`${JSON.stringify(parse(loadSource(rest[0], apf).data), null, 1)}\n`);
    return 0;
  }
  if (cmd === '--to-toml' && (rest.length === 1 || rest.length === 2)) {
    const { data, shown: label } = loadSource(rest[0], apf);
    const text = toToml(parse(data), label);
    if (rest.length === 1) { process.stdout.write(text); return 0; }
    fs.writeFileSync(rest[1], text);
    console.log(`spd: ${rest[1]} written from ${label}`);
    return 0;
  }
  if (cmd === '--from-toml' && rest.length === 2) {
    const data = fromToml(fs.readFileSync(rest[0], 'utf8'), { apf, dir: path.dirname(path.resolve(rest[0])) });
    fs.writeFileSync(rest[1], data);
    console.log(`spd: ${rest[1]} written (${data.length} bytes)`);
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
    console.error(`spd: ${error.message}`);
    code = 1;
  }
  process.exit(code);
}
