#!/usr/bin/env node
// Adventure auto-save check (opga-recomp issue 5: runtime/src/mods/bundled/adventure-autosave.cpp).
//
//   node tools/adventure-save-check.mjs <case> [...]      ("all" runs every case)
//
// Each case is one windowed run of build/native/opga-recomp.exe through tools/run.ps1 with the quicker start, on a copy
// of the developer's memory card (build/native/UserData/USA is moved aside and put back afterwards). The route is the
// one of tools/mouse-menus-check.mjs "adventure": main menu -> Grand Adventure -> Luffy -> intro pages -> sea map.
// OPGA_TEST_ADVENTURE_SAVE=1 makes the first idle frame of the map save, as a battle's return would, and dumps the
// record after the save (build/native/adventure_record.bin).
//   save:  [mods.adventure-autosave] adventure_auto_save = true. Expect the save lines in order, the GCI rewritten, Luffy's slot in the
//          dumped record used and equal to the GCI's copy, and "Saving" in the screenshots taken while saving.
//   off:   the option off (default). Expect no save line and the GCI untouched.
//   credits / creditsoff: OPGA_TEST_CREDITS=2 opens the credits in place of the first top menu and leaves an unlock
//          notice in the record (so the record differs from its copy); a click skips the scroll. With the option on the
//          main menu after the credits runs the game's auto-save test and saves with the hidden window; off, it does not.
// Artifacts: build/logs/adventure-save/<case>.log, <case>_<s>.png, <case>.gci.
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'adventure-save');
const NATIVE = path.join(ROOT, 'build', 'native');
const USA = path.join(NATIVE, 'UserData', 'USA');
const BACKUP = `${USA}.adventure-backup`;
const GCI = path.join(USA, 'Card A', 'AF-GOQE-ONE PIECE_GRAND ADVENTURE.gci');
const DUMP = path.join(NATIVE, 'adventure_record.bin');
const W = 1280, H = 720;
const at = (fx, fy) => `MOVE_${Math.round(W * fx)}_${Math.round(H * fy)}`;
const ROUTE = ['14:KEY_Return', `18:${at(0.25, 0.29)}`, '18.5:MOUSE_LEFT', `28:${at(0.15, 0.84)}`, '28.5:MOUSE_LEFT',
  '34:MOUSE_LEFT', '37:MOUSE_LEFT', '40:MOUSE_LEFT', '43:MOUSE_LEFT', `47:${at(0.98, 0.02)}`];
// Record offsets (vault entities/save-record, "GCI file"): record offset x is at GCI offset 0x2090 + x (0x40 GCI header,
// banner and icon, 0x10 bytes "GANB" + sums). Slot of captain c: used word +0x1658 + 0x214 c, state +0x165C + 0x214 c.
const GCI_RECORD = 0x2090;

const CREDITS_ROUTE = ['20:MOUSE_LEFT', '23:MOUSE_LEFT', `23.3:${at(0.98, 0.02)}`];

const CASES = {
  save: {
    seconds: 60, shots: [44.5, 45, 45.5, 46, 46.5, 47, 47.5, 48.5, 55], config: '[mods.adventure-autosave]\nadventure_auto_save = true\n',
    expect: [/adventure save: saving test \(captain 0/, /adventure save: "Saving" hint cut from message picture 45/,
      /adventure save: saved$/],
    forbid: [/memory-card window shown/],
    gciChanged: true,
  },
  // OPGA_TEST_ADVENTURE_SAVE=4: as save, with the game's own Auto Save turned off first: nothing is written.
  gameautosaveoff: {
    seconds: 56, shots: [47], config: '[mods.adventure-autosave]\nadventure_auto_save = true\n', env: { OPGA_TEST_ADVENTURE_SAVE: '4' },
    expect: [/adventure save: test: the game's Auto Save turned off \(option 0\)/, /adventure save: no save \(test\): the game's Auto Save is off/],
    forbid: [/adventure save: saving/, /CARD: write/],
    gciChanged: false,
  },
  off: {
    seconds: 60, shots: [52], config: '',
    expect: [],
    forbid: [/adventure save:/],
    gciChanged: false,
  },
  // Into the first port's battle (Fusha Village, a Rumble Battle: port click, A on the panel, the fighter select, its
  // costume page, the rules board), pause, Forfeit, Yes: an adventure battle's Forfeit goes straight back to the sea
  // map (801A68F0), which saves once the map is idle. G is A here (the pointer ignores clicks beside menu items).
  battle: {
    seconds: Number(process.env.ADV_SECONDS ?? 106), shots: (process.env.ADV_SHOTS ?? '95,96,96.5,97,97.5,98,98.5,99,100,102').split(',').map(Number),
    config: '[mods.adventure-autosave]\nadventure_auto_save = true\n[keyboard]\na = ["Mouse Left", "G"]\n',
    route: [...ROUTE.slice(0, -1), ...(process.env.ADV_BATTLE ?? `52:${at(0.62, 0.31)};52.5:MOUSE_LEFT;57:KEY_G;61:KEY_G;65:KEY_G;68:KEY_G;71:KEY_G;79:KEY_G;82:KEY_G;88:KEY_Return;90:KEY_Down;91.5:KEY_G;93.5:KEY_Up;94.5:KEY_G;95:${at(0.98, 0.02)}`).split(';')],
    env: { OPGA_TEST_ADVENTURE_SAVE: '2' },
    expect: [/adventure save: saving after a battle/, /adventure save: saved$/],
    forbid: [/memory-card window shown/],
    gciChanged: true,
  },
  // OPGA_TEST_ADVENTURE_SAVE=3 opens every area; map menu (right click) -> World Map -> another area: it is loaded inside
  // the map task (801A0E8C -> 801A22F4 -> 801A2240), the same way as YES on 'Go to the next map?', and saves once the
  // new area's map is idle.
  area: {
    seconds: Number(process.env.ADV_SECONDS ?? 112), shots: (process.env.ADV_SHOTS ?? '64,72,90,100,102,103,104,105,106').split(',').map(Number),
    config: '[mods.adventure-autosave]\nadventure_auto_save = true\n[keyboard]\na = ["Mouse Left", "G"]\n',
    // World Map item 19 is the cell right of the current area (24); then A through the new area's opening script.
    route: [...ROUTE.slice(0, -1), ...(process.env.ADV_AREA ?? [`52:${at(0.5, 0.6)}`, '55:MOUSE_RIGHT', `59:${at(0.2, 0.25)}`, '59.5:MOUSE_LEFT',
      `63:${at(0.29, 0.67)}`, `63.5:${at(0.2905, 0.67)}`, ...[66, 70, 74, 76, 78.5, 81, 83.5, 86, 88.5, 91, 93.5, 96, 98.5, 101].map((t) => `${t}:KEY_G`),
      `101.5:${at(0.98, 0.02)}`].join(';')).split(';')],
    env: { OPGA_TEST_ADVENTURE_SAVE: '3' },
    expect: [/adventure save: test: every area opened/, /adventure save: (saving|nothing new to save) after an area change/],
    forbid: [/memory-card window shown/],
    gciChanged: true,
  },
  credits: {
    seconds: 34, shots: [23.5, 24, 24.5, 25, 25.5, 26, 28], config: '[mods.adventure-autosave]\nadventure_auto_save = true\n',
    route: CREDITS_ROUTE, env: { OPGA_TEST_CREDITS: '2', OPGA_TEST_ADVENTURE_SAVE: '' },
    expect: [/credits: started/, /adventure save: the credits are over/, /adventure save: "Saving" hint cut/,
      /adventure save: saved after the credits/, /credits: main menu/],
    forbid: [/memory-card window shown/],
    gciChanged: true, slotCheck: false,
  },
  creditsoff: {
    seconds: 34, shots: [26], config: '',
    route: CREDITS_ROUTE, env: { OPGA_TEST_CREDITS: '2', OPGA_TEST_ADVENTURE_SAVE: '' },
    expect: [/credits: started/, /credits: main menu/],
    forbid: [/adventure save:/],
    gciChanged: false, slotCheck: false,
  },
};

function runCase(name) {
  const c = CASES[name];
  if (!c) throw new Error(`unknown case ${name}`);
  const started = Date.now();
  fs.rmSync(DUMP, { force: true });
  const before = fs.existsSync(GCI) ? fs.readFileSync(GCI) : null;
  const script = (c.route ?? ROUTE).map((s) => (s.split(':').length === 2 ? `${s}:0.1` : s)).join(';');
  const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'),
    '-Seconds', String(c.seconds), '-ShotAt', c.shots.join(','), '-QuickStart',
    '-ConfigExtra', `[video]\nwindow_width = ${W}\nwindow_height = ${H}\nforce_aspect = false\n${c.config}`], {
    cwd: ROOT, encoding: 'utf8', windowsHide: true,
    env: { ...process.env, OPGA_INPUT_SCRIPT: script, OPGA_PAD_ISOLATE: '', OPGA_PAD_SCRIPT: '', OPGA_TEST_ADVENTURE_SAVE: '1', ...(c.env ?? {}) },
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  if (p.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log for ${name} (exit ${p.status})`);
  }
  fs.copyFileSync(log, path.join(OUT, `${name}.log`));
  for (const t of c.shots) {
    const src = path.join(ROOT, 'build', 'logs', `run_${t}.png`);
    if (fs.existsSync(src)) fs.copyFileSync(src, path.join(OUT, `${name}_${t}.png`));
  }
  const after = fs.existsSync(GCI) ? fs.readFileSync(GCI) : null;
  if (after) fs.copyFileSync(GCI, path.join(OUT, `${name}.gci`));
  const lines = fs.readFileSync(log, 'utf8').split(/\r?\n/);
  const problems = [];
  let from = 0;
  for (const re of c.expect) {
    const i = lines.findIndex((l, k) => k >= from && re.test(l));
    if (i < 0) problems.push(`missing ${re}`);
    else from = i + 1;
  }
  for (const re of c.forbid) if (lines.some((l) => re.test(l))) problems.push(`unexpected ${re}`);
  const changed = !before || !after || !before.equals(after);
  if (changed !== c.gciChanged) problems.push(`GCI ${changed ? 'changed' : 'unchanged'}`);
  if (c.slotCheck === false) {
    // no slot to compare
  } else if (c.gciChanged && after && fs.existsSync(DUMP)) {
    const dump = fs.readFileSync(DUMP);
    const used = dump.readUInt32BE(0x1658), slot = dump.subarray(0x165C, 0x165C + 0x210);
    const cardUsed = after.readUInt32BE(GCI_RECORD + 0x1658), cardSlot = after.subarray(GCI_RECORD + 0x165C, GCI_RECORD + 0x165C + 0x210);
    if (used !== 1) problems.push(`Luffy's slot used word ${used}`);
    if (cardUsed !== 1 || !slot.equals(cardSlot)) problems.push('the GCI does not hold the dumped slot');
    if (!dump.subarray(0, 0x2218).equals(dump.subarray(0x2218, 0x4430))) problems.push('the compare copy differs from the record after the save');
    console.log(`      slot: used ${used}, area ${slot[0]}, crew ${[...slot.subarray(3, 11)].map((b) => b.toString(16)).join(' ')}`);
  } else if (c.gciChanged) {
    problems.push('no record dump');
  }
  console.log(`${problems.length ? 'FAIL' : 'pass'} ${name}${problems.length ? `: ${problems.join('; ')}` : ''}`);
  return problems.length === 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const names = process.argv.slice(2);
  const list = names.includes('all') ? Object.keys(CASES) : names;
  if (!list.length) throw new Error('name a case');
  fs.mkdirSync(OUT, { recursive: true });
  if (fs.existsSync(BACKUP)) throw new Error(`${BACKUP} exists: restore or remove it first`);
  const hadCard = fs.existsSync(USA);
  if (hadCard) fs.renameSync(USA, BACKUP);
  let ok = true;
  try {
    for (const name of list) {
      fs.rmSync(USA, { recursive: true, force: true });
      if (hadCard) fs.cpSync(BACKUP, USA, { recursive: true });
      ok = runCase(name) && ok;
    }
  } finally {
    fs.rmSync(USA, { recursive: true, force: true });
    if (hadCard) fs.renameSync(BACKUP, USA);
  }
  process.exit(ok ? 0 : 1);
}
