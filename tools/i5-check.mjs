#!/usr/bin/env node
// Frame rate under a graphics load the GPU cannot keep up with (STATUS.md I5). Boots on an empty memory card (the dev
// card folder is moved aside and restored), goes to the main menu and stays there, once per run named on the command line:
//   node tools/i5-check.mjs <name>:<resolution>:<interpolation>[:<refresh Hz>[:<seconds>[:vsync]]] ...
// OPGA_TEST_ADAPTER=integrated picks the slow GPU of a machine with two; the refresh rate is only claimed
// (OPGA_TEST_REFRESH_HZ), so interpolation can be tested on a 60 Hz display. Logs: build/logs/issue1/i5/<name>.log.
// I5_BATTLE=1 plays the Versus battle of m9-check.mjs instead (fight from about t=118).
// OPGA_TEST_PICTURE_MS=<ms> gives every drawn picture a fixed cost, like a slower GPU. Prints the game's frames per
// second from t=50 (main menu) on, or from t=5 (memory-card prompt) in a run under 60 s; the controller's "interpolation slots" lines are in the log.
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { RUNS } from './m9-check.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'issue1', 'i5');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const BACKUP = `${USA}.i5-backup`;
const PAD = ['8:LEFT:0.2', '9:A:0.2', '16:START:0.2', '20:A:0.2', '30:START:0.2', '34:A:0.2', '44:START:0.2'].join(';');

fs.mkdirSync(OUT, { recursive: true });
if (fs.existsSync(BACKUP)) throw new Error(`${BACKUP} exists: restore or remove it first`);
const hadCard = fs.existsSync(USA);
if (hadCard) fs.renameSync(USA, BACKUP);
try {
  for (const spec of process.argv.slice(2)) {
    const [name, scale, fps, hz = '', seconds = '78', vsync = ''] = spec.split(':');
    fs.rmSync(USA, { recursive: true, force: true });
    const config = `[video]\nresolution_multiplier = ${Number(scale).toFixed(1)}\nframe_interpolation_fps = ${fps}\nwindow_width = 1177\nwindow_height = 698\nvsync = ${vsync === 'vsync'}\nwidescreen = false`;
    const from = Number(seconds) < 60 ? 5 : 50; // a short run stays at the memory-card prompt
    const started = Date.now();
    const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-Command',
      `& '${path.join(ROOT, 'tools', 'run.ps1')}' -Seconds ${seconds} -ShotAt '${Math.min(process.env.I5_BATTLE ? 130 : 60, Number(seconds) - 2)}' -ConfigExtra "${config.replaceAll('\n', '`n')}"`], {
      cwd: ROOT, encoding: 'utf8', windowsHide: true,
      env: { ...process.env, OPGA_INPUT_SCRIPT: '', OPGA_PAD_ISOLATE: '1', OPGA_PAD_SCRIPT: process.env.I5_BATTLE ? RUNS.find((r) => r.name === 'battle').pad : PAD, OPGA_TEST_REFRESH_HZ: hz },
    });
    const log = path.join(ROOT, 'build', 'logs', 'run.log');
    if (!fs.existsSync(log) || fs.statSync(log).mtimeMs < started) throw new Error(`no log for ${name}: ${p.stderr}`);
    fs.copyFileSync(log, path.join(OUT, `${name}.log`));
    const shot = path.join(ROOT, 'build', 'logs', `run_${Math.min(process.env.I5_BATTLE ? 130 : 60, Number(seconds) - 2)}.png`);
    if (fs.existsSync(shot)) fs.copyFileSync(shot, path.join(OUT, `${name}.png`));
    const text = fs.readFileSync(log, 'utf8');
    const rates = [...text.matchAll(/status t=(\d+)s copies=\d+ \(\+(\d+)\)/g)].filter((m) => Number(m[1]) >= from).map((m) => Number(m[2]));
    const mean = rates.reduce((a, b) => a + b, 0) / rates.length;
    console.log(`${name}: ${text.match(/Device: (.*)/)?.[1]} ${scale}x interpolation ${fps} mean ${mean.toFixed(1)} FPS: ${rates.join(' ')}`);
    for (const m of text.matchAll(/interpolation slots.*/g)) console.log(`  ${m[0]}`);
    const slow = [...text.matchAll(/\[opga\] slow t=(\d+).*/g)].filter((m) => Number(m[1]) >= from).map((m) => m[0]);
    if (slow.length) console.log(`  ${slow.length} slow seconds, e.g. ${slow[slow.length >> 1]}`);
  }
} finally {
  fs.rmSync(USA, { recursive: true, force: true });
  if (hadCard) fs.renameSync(BACKUP, USA);
}
