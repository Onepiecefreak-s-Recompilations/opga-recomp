#!/usr/bin/env node
// Cheats menu check (runtime/src/mods/bundled/cheats-menu.cpp; vault entities/battle-pause-menu-and-cheats).
//
//   node tools/cheats-check.mjs [--seconds N]      (about 4 minutes; opens the game window once)
//
// One windowed run of build/native/opga-recomp.exe through tools/run.ps1 on an empty memory card (the dev card folder
// build/native/UserData/USA is moved aside and restored), OPGA_PAD_ISOLATE=1 so only the scripted controller input
// reaches the game, OPGA_TRACE_BATTLE=1 for the battle clock. Route: tools/m9-check.mjs "battle" up to the fight
// (Versus > Single Player, # of Wins 1, Time Limit 60, Luffy against the CPU's pick, random stage). In the fight:
// START opens the pause menu, UP wraps the cursor to the last item (Cheats, the runtime's item 8), A opens the selector,
// A turns on Infinite HP (entry 0), DOWN DOWN A No Knockdown (entry 2), DOWN DOWN A Infinite time (entry 4), B back
// (at 154, so a screenshot catches the selector), START closes the pause. Player 1 then stands still and the CPU attacks.
// Judged from the log, which is how the module shows its work ("cheats_menu: ..." lines, the first 3 per cheat):
//   ready      the labels were made from the game's menu font (the Cheats item is in the pause menu)
//   toggles    "Infinite HP on", "No Knockdown on", "Infinite time on" in that order, and no other cheat turned on
//   hp         after Infinite HP on: "Infinite HP: P1 damage set to 0" or "P1 HP refilled"
//   knockdown  after No Knockdown on: "No Knockdown: P1 knockdown turned into a flinch"
//   clock      after Infinite time on: "Infinite time: battle clock held at <n>", and the traced clock (remaining) is the
//              same in every battle second from 3 s after the toggle to the end of the run (at least 30 s) while
//              elapsed keeps rising: the 60 s time limit never runs out
//   round      the round is still on at the end (start != 0 in the last trace): P1 was not KO'd, time did not run out
//   errors     no fatal / unknown / unimplemented lines
// Artifacts: build/logs/cheats/run.log, run_<s>.png. Exit 0 = all pass, 1 = a check failed, 2 = the run failed.
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'cheats');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const BACKUP = `${USA}.cheats-backup`;

const argSeconds = process.argv.indexOf('--seconds');
const SECONDS = argSeconds > 0 ? Number(process.argv[argSeconds + 1]) : 230;

// Same route as tools/m9-check.mjs "battle" up to the fight (script times count from the game's first PADRead).
const ROUTE = ['8:LEFT:0.2', '9:A:0.2', '16:START:0.2', '20:A:0.2', '30:START:0.2', '34:A:0.2', '44:START:0.2',
  '47:DOWN:0.15', '48:A:0.2',                                                       // main menu -> Grand Battle
  '52:A:0.2', '55:DOWN:0.15', '56:A:0.2',                                            // Versus -> Single Player
  '60:DOWN:0.15', '61.5:DOWN:0.15', '63:A:0.15', '64.5:DOWN:0.15', '66:A:0.15',      // # of Wins -> 1
  '67.5:DOWN:0.15', '69:A:0.15', '70.5:DOWN:0.15', '72:A:0.15',                      // Time Limit -> 60
  '73.5:UP:0.15', '75:UP:0.15', '76.5:UP:0.15', '78:A:0.2',                          // Proceed!
  '82:A:0.2', '86:A:0.2', '90:A:0.2', '94:A:0.2', '98:START:0.2', '102:A:0.2',       // fighters, supports
  '106:A:0.2', '110:A:0.2', '114:A:0.2'];                                            // stage (random), go
// The fight starts at about 122 s.
const CHEATS = ['128:START:0.2',                       // pause menu
  '130:UP:0.15', '132:A:0.2',                          // cursor to Cheats (last item), open the selector
  '134:A:0.2',                                         // Infinite HP
  '135.5:DOWN:0.15', '136.5:DOWN:0.15', '138:A:0.2',   // No Knockdown
  '139.5:DOWN:0.15', '140.5:DOWN:0.15', '142:A:0.2',   // Infinite time
  '154:B:0.2', '156:START:0.2'];                       // back to the list (late, for the screenshot), close the pause
const PAD = [...ROUTE, ...CHEATS].join(';');
// Screenshot times count from the process start; the script clock starts 1-6 s later (it varies from run to run).
// 150: the selector with the three cheats on (script 144-149), then the fight with the cheats at work.
const SHOTS = [126, 150, 175, 205, SECONDS - 4];

const errorRx = /fatal|unknown AX command|OPGA_TODO|unhandled|unimplemented|panic|assert(ion)? fail|access violation|guest crash/i;

function run() {
  const started = Date.now();
  const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'),
    '-Seconds', String(SECONDS), '-ShotAt', SHOTS.join(',')], {
    cwd: ROOT, encoding: 'utf8', windowsHide: true,
    env: { ...process.env, OPGA_INPUT_SCRIPT: '', OPGA_TEST_ITD: '', OPGA_AUDIO_DUMP: '', OPGA_HLE_CHEATS: '',
      OPGA_PAD_ISOLATE: '1', OPGA_PAD_SCRIPT: PAD, OPGA_TRACE_BATTLE: '1' },
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  if (p.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log (exit ${p.status}${p.error ? `, ${p.error.message}` : ''})`);
  }
  fs.copyFileSync(log, path.join(OUT, 'run.log'));
  for (const t of SHOTS) {
    const src = path.join(ROOT, 'build', 'logs', `run_${t}.png`);
    if (fs.existsSync(src)) fs.copyFileSync(src, path.join(OUT, `run_${t}.png`));
  }
  return fs.readFileSync(log, 'utf8').split(/\r?\n/);
}

function judge(lines) {
  const results = [];
  const check = (name, ok, detail = '') => results.push({ name, ok: Boolean(ok), detail });
  const find = (rx, from = 0) => { const i = lines.findIndex((l, k) => k >= from && rx.test(l)); return i; };

  check('ready: Cheats labels made from the game menu font', find(/cheats_menu: \d+ labels made from \d+ words/) >= 0);

  const hpOn = find(/cheats_menu: Infinite HP on$/), kdOn = find(/cheats_menu: No Knockdown on$/);
  const timeOn = find(/cheats_menu: Infinite time on$/);
  const others = lines.filter((l) => /cheats_menu: (Infinite Gauge|Always Defense Break) on$|cheats_menu: .* off$/.test(l));
  check('toggles: Infinite HP, No Knockdown, Infinite time on, in order, nothing else',
    hpOn >= 0 && kdOn > hpOn && timeOn > kdOn && others.length === 0,
    `HP line ${hpOn}, knockdown line ${kdOn}, time line ${timeOn}${others.length ? `; also: ${others.join(' | ')}` : ''}`);

  const hp = hpOn >= 0 ? lines.filter((l, k) => k > hpOn && /cheats_menu: Infinite HP: P1 (damage set to 0|HP refilled)/.test(l)) : [];
  check('hp: P1 damage cancelled or HP refilled', hp.length > 0, `${hp.length} lines`);

  const kd = kdOn >= 0 ? lines.filter((l, k) => k > kdOn && /cheats_menu: No Knockdown: P1 knockdown turned into a flinch/.test(l)) : [];
  check('knockdown: a P1 knockdown turned into a flinch', kd.length > 0, `${kd.length} lines`);

  // Battle trace: "[opga] battle t=<s>s retraces=<n> start=<f> remaining=<f> elapsed=<f>"
  const trace = lines.map((l, k) => ({ k, m: l.match(/\[opga\] battle t=(\d+)s retraces=\d+ start=([\d.-]+) remaining=([\d.-]+) elapsed=([\d.-]+)/) }))
    .filter((x) => x.m).map(({ k, m }) => ({ k, t: Number(m[1]), start: Number(m[2]), remaining: Number(m[3]), elapsed: Number(m[4]) }));
  const held = timeOn >= 0 ? lines.filter((l, k) => k > timeOn && /cheats_menu: Infinite time: battle clock held at \d+/.test(l)) : [];
  let clockOk = false, clockDetail = 'no toggle';
  if (timeOn >= 0) {
    const toggleT = trace.filter((x) => x.k < timeOn).at(-1)?.t ?? 0;
    // From 3 s after the toggle (the pause stays open until START at 156; its clock does not run) to the end.
    const after = trace.filter((x) => x.t >= toggleT + 3 && x.start > 0);
    const values = new Set(after.map((x) => x.remaining));
    const span = after.length ? after.at(-1).t - after[0].t : 0;
    const elapsedRises = after.length > 1 && after.at(-1).elapsed > after[0].elapsed;
    clockOk = held.length > 0 && after.length > 0 && span >= 30 && values.size === 1 && elapsedRises;
    clockDetail = `${held.length} held lines; ${after.length} traced seconds over ${span} s, remaining ${[...values].join('/')}, `
      + `elapsed ${after[0]?.elapsed ?? '-'} -> ${after.at(-1)?.elapsed ?? '-'}`;
  }
  check('clock: battle clock held (remaining constant >= 30 s, elapsed rising)', clockOk, clockDetail);

  const last = trace.at(-1);
  check('round: still on at the end of the run (not KO, not time up)', last && last.start > 0 && last.remaining > 0,
    last ? `last trace t=${last.t}s start=${last.start} remaining=${last.remaining}` : 'no battle trace');

  const errs = lines.filter((l) => errorRx.test(l));
  check('errors: no fatal / unknown / unimplemented lines', errs.length === 0, errs.slice(0, 3).join(' | '));
  return results;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  fs.mkdirSync(OUT, { recursive: true });
  for (const f of fs.readdirSync(OUT)) fs.rmSync(path.join(OUT, f), { force: true, recursive: true });
  if (fs.existsSync(BACKUP)) { console.error(`${BACKUP} exists: restore or remove it first`); process.exit(2); }
  const hadCard = fs.existsSync(USA);
  if (hadCard) fs.renameSync(USA, BACKUP);
  let lines;
  try {
    fs.rmSync(USA, { recursive: true, force: true });
    lines = run();
  } catch (e) {
    console.error(`cheats-check: ${e.message}`);
    process.exitCode = 2;
  } finally {
    fs.rmSync(USA, { recursive: true, force: true });
    if (hadCard) fs.renameSync(BACKUP, USA);
  }
  if (lines) {
    const results = judge(lines);
    for (const r of results) console.log(`${r.ok ? 'pass' : 'FAIL'} ${r.name}${r.detail ? ` (${r.detail})` : ''}`);
    const passed = results.filter((r) => r.ok).length;
    console.log(`cheats-check: ${passed === results.length ? 'PASS' : 'FAIL'} ${passed}/${results.length}`);
    process.exitCode = passed === results.length ? 0 : 1;
  }
}
