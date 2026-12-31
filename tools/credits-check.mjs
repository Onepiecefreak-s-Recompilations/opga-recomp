#!/usr/bin/env node
// Credits skip check: on every emulated controller the button that does what the left mouse button does (A unless
// remapped) ends the staff roll; another button, and the same one while the F10 menu is open, do not.
//   node tools/credits-check.mjs [case ...]     (all: about two minutes, nine headless instances at a time)
// OPGA_TEST_CREDITS=1 opens the credits in place of the first main menu (about 26 s after the start). Logs:
// build/logs/controls/credits-<case>.log. Do not run it beside the other checks. Exit 0 = all pass.
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { ROOT, INSTANCES, prepareInstance } from './instance.mjs';

const ROUTE = '8:LEFT:0.2;9:A:0.2;' + [12, 15, 18, 21, 24].map((t) => `${t}:START:0.2;${t + 1.5}:A:0.2`).join(';');
const LOGS = path.join(ROOT, 'build', 'logs', 'controls');
// More runtime options for every run, as tools/run.ps1 takes them (e.g. '--disable-mod credits-skip').
const EXTRA_ARGS = (process.env.OPGA_RUN_EXTRA_ARGS ?? '').split(/\s+/).filter(Boolean);
const PADS = ['xbox360', 'xboxone', 'xboxseries', 'ps3', 'ps4', 'ps5', 'gamecube', 'gamecube2', 'switchpro', 'switch2pro', 'joyconpair', 'joycon2pair',
  'joyconleft', 'joyconright', 'steam1', 'steam2', 'steamdeck'];
// skip: the input that must end the credits; not: inputs that must do nothing.
const CASES = {
  ...Object.fromEntries(PADS.map((pads) => [pads, { pads, skip: 'PAD1_a', not: ['PAD1_b', 'PAD1_start'] }])),
  // A moved to another button of the pad: that one skips, the old one does not.
  remapped: { pads: 'ps5', setup: '3:KEY_F10:0.1;3.4:CLICK_menu.controls:0.3;3.9:CLICK_device:0.3;4.4:CLICK_choice.1:0.3;5:CLICK_bind.a.0:0.3;5.4:PAD1_leftshoulder:0.15;6.2:KEY_F10:0.1', skip: 'PAD1_leftshoulder', not: ['PAD1_a'] },
  // The left mouse button moved to B, L or a stick direction: the pad's button for that control skips.
  mouseonb: { pads: 'xbox360', config: 'a = ["G"]\nb = ["Mouse Left"]', skip: 'PAD1_x', not: ['PAD1_a'] },
  mouseonl: { pads: 'steam2', config: 'a = ["G"]\nl = ["Mouse Left"]', skip: 'PAD1_lefttrigger', not: ['PAD1_a'] },
  mouseonstick: { pads: 'switchpro', config: 'a = ["G"]\nstick_up = ["Mouse Left"]', skip: 'PAD1_lefty-', not: ['PAD1_a', 'PAD1_lefty+'] },
  mouseoff: { pads: 'ps4', config: 'a = ["G"]', skip: 'PAD1_a', not: ['KEY_G'] },
  port2: { pads: 'ps4,xbox360', skip: 'PAD2_a', not: ['PAD2_b'] },
  mouse: { skip: 'MOUSE_LEFT', not: ['MOUSE_RIGHT', 'KEY_Space'] },
  // Held since before the credits: only a new press counts.
  held: { pads: 'xbox360', before: '24:PAD1_a:6', skip: 'PAD1_a', not: ['PAD1_b'] },
};

const results = [];
async function run(name) {
  const c = CASES[name], steps = [];
  let t = name === 'held' ? 31 : 29;
  for (const input of c.not) { steps.push(`${t}:${input}:0.15`); t += 0.8; }
  steps.push(`${t}:KEY_F10:0.1`, `${t + 0.7}:${c.skip}:0.15`, `${t + 1.4}:KEY_F10:0.1`); t += 2.2;
  steps.push(`${t}:${c.skip}:0.15`);
  const script = [c.setup, c.before, ...steps].filter(Boolean).join(';');
  const dir = prepareInstance(`credits-${name}`, c.config ? `[keyboard]\n${c.config}\n` : '');
  const env = { ...process.env, OPGA_TEST_CREDITS: '1', OPGA_PAD_SCRIPT: ROUTE, OPGA_INPUT_SCRIPT: script, OPGA_VIRTUAL_PADS: c.pads ?? '' };
  const text = await new Promise((resolve, reject) => {
    let out = '';
    const child = spawn(path.join(dir, 'opga-recomp.exe'), ['--headless', ...EXTRA_ARGS], { cwd: dir, env, windowsHide: true });
    const timer = setTimeout(() => child.kill(), (t + 14) * 1000);
    const read = (b) => { out += b; if (out.includes('credits: main menu')) setTimeout(() => child.kill(), 300); };
    child.stdout.on('data', read); child.stderr.on('data', read); child.on('error', reject);
    child.on('exit', () => { clearTimeout(timer); resolve(out); });
  });
  fs.writeFileSync(path.join(LOGS, `credits-${name}.log`), text);
  const at = (what, from = 0) => text.indexOf(what, from);
  const inputs = [...text.matchAll(/PAD: input script (.+?) at [\d.]+ s/g)];
  const last = inputs.at(-1), started = at('credits: started'), skipped = at('credits: skipped');
  const first = inputs.find((m) => m.index > started && m[1] === c.not[0]);
  const problems = [];
  if (/no item|unknown input/.test(text)) problems.push('a scripted input failed');
  if (started < 0) problems.push('the credits did not start');
  if (inputs.length !== script.split(';').length) problems.push(`${inputs.length} inputs ran`);
  if (!first) problems.push('the other buttons were not pressed during the credits');
  if (skipped < 0) problems.push('not skipped');
  else if (last[1] !== c.skip || skipped < last.index) problems.push('skipped too early');
  if (at('credits: main menu') < 0) problems.push('no main menu afterwards');
  results.push({ name, ok: !problems.length, text: problems.join(', ') || text.match(/skipped at frame \d+/)[0] });
}

const wanted = process.argv.slice(2);
for (const n of wanted) if (!CASES[n]) { console.error(`unknown case ${n}; cases: ${Object.keys(CASES).join(' ')}`); process.exit(2); }
fs.mkdirSync(LOGS, { recursive: true });
const queue = wanted.length ? wanted : Object.keys(CASES);
await Promise.all(Array.from({ length: 9 }, async () => { for (let n; (n = queue.shift());) { await run(n); fs.rmSync(path.join(INSTANCES, `credits-${n}`), { recursive: true, force: true }); } }));
for (const r of results) console.log(`${r.ok ? 'PASS' : 'FAIL'}  ${r.name}: ${r.text}`);
console.log(`[credits-check] ${results.filter((r) => r.ok).length}/${results.length} pass`);
process.exit(results.every((r) => r.ok) ? 0 : 1);
