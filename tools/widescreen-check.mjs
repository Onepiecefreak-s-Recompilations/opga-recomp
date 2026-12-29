#!/usr/bin/env node
// Widescreen check (opga-recomp issue 6): the same scripted boot -> title -> main menu -> Grand Battle Versus run as
// tools/m9-check.mjs, played once with native widescreen ([video] widescreen = true, a 16:9 window) and once with the
// game's 4:3 picture ([video] widescreen = false), on an empty memory card (the dev card folder is moved aside and
// restored), with OPGA_PAD_ISOLATE=1 so only the scripted input reaches the game.
//
// Screenshots at the same moments of both runs: the opening movie, the title, the main menu, the battle settings, the
// character and stage select, the battle and its end. Artifacts in build/logs/widescreen/: <run>.log, <run>_<s>.png,
// summary.json with, per screenshot, the share of the picture's width that is not black in the left and right
// eighths (a native wide 3D scene fills them, a 4:3 picture or a pillarboxed movie leaves them black).
//
// Usage: node tools/widescreen-check.mjs [--only wide|narrow] [--seconds N] [--shots t1,t2,...] [--pad-extra "t:BTN:dur;..."] [--pad <whole pad script>]   (about 9 minutes for both)

import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { RUNS as M9 } from './m9-check.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'widescreen');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const BACKUP = path.join(ROOT, 'build', 'native', 'UserData', 'USA.widescreen-backup');

const battle = M9.find((r) => r.name === 'battle');
const DEFAULT_SHOTS = [24, 38, 46, 50, 62, 84, 100, 112, 126, 134, 150, 180, 212, 232];

const args = process.argv.slice(2);
const only = args.includes('--only') ? args[args.indexOf('--only') + 1] : null;
const seconds = args.includes('--seconds') ? Number(args[args.indexOf('--seconds') + 1]) : battle.seconds;
const PAD = args.includes('--pad') ? args[args.indexOf('--pad') + 1] : args.includes('--pad-extra') ? `${battle.pad};${args[args.indexOf('--pad-extra') + 1]}` : battle.pad;
const SHOTS = args.includes('--shots') ? args[args.indexOf('--shots') + 1].split(',').map(Number) : DEFAULT_SHOTS;

const RUNS = [
  { name: 'wide', config: '[video]\nwidescreen = true\nforce_aspect = false\nmodel_outline = true\n' },
  { name: 'narrow', config: '[video]\nwidescreen = false\nforce_aspect = false\nmodel_outline = true\n' },
].filter((r) => !only || r.name === only);

// Share of non-black pixels in the left and right eighths of a PNG, read through System.Drawing.
function edgeCoverage(png) {
  const ps = `Add-Type -AssemblyName System.Drawing; $b = [System.Drawing.Bitmap]::FromFile('${png.replace(/'/g, "''")}');
$w = $b.Width; $h = $b.Height; $e = [int]($w / 8); $l = 0; $r = 0; $n = 0
for ($y = 40; $y -lt $h - 8; $y += 6) { for ($x = 8; $x -lt $e; $x += 4) { $n++
  $p = $b.GetPixel($x, $y); if ($p.R + $p.G + $p.B -gt 24) { $l++ }
  $q = $b.GetPixel($w - 1 - $x, $y); if ($q.R + $q.G + $q.B -gt 24) { $r++ } } }
$b.Dispose(); "$w $h $([math]::Round($l / $n, 3)) $([math]::Round($r / $n, 3))"`;
  const p = spawnSync('powershell', ['-NoProfile', '-Command', ps], { encoding: 'utf8', windowsHide: true });
  const [width, height, left, right] = p.stdout.trim().split(/\s+/).map(Number);
  return { width, height, left, right };
}

function run(r) {
  const started = Date.now();
  const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'), '-Seconds', String(seconds),
    '-ShotAt', SHOTS.filter((t) => t < seconds).join(','), '-ConfigExtra', r.config], {
    cwd: ROOT, encoding: 'utf8', windowsHide: true,
    env: { ...process.env, OPGA_INPUT_SCRIPT: '', OPGA_TEST_ITD: '', OPGA_PAD_ISOLATE: '1', OPGA_PAD_SCRIPT: PAD, OPGA_AUDIO_DUMP: '' },
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  if (p.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log for ${r.name} (exit ${p.status}${p.error ? `, ${p.error.message}` : ''})`);
  }
  fs.copyFileSync(log, path.join(OUT, `${r.name}.log`));
  const shots = {};
  for (const t of SHOTS) {
    const src = path.join(ROOT, 'build', 'logs', `run_${t}.png`);
    if (!fs.existsSync(src)) continue;
    const dst = path.join(OUT, `${r.name}_${t}.png`);
    fs.copyFileSync(src, dst);
    shots[t] = edgeCoverage(dst);
  }
  return shots;
}

fs.mkdirSync(OUT, { recursive: true });
if (fs.existsSync(BACKUP)) throw new Error(`${BACKUP} exists: restore or remove it first`);
const hadCard = fs.existsSync(USA);
if (hadCard) fs.renameSync(USA, BACKUP);
const summaryPath = path.join(OUT, 'summary.json');
const summary = fs.existsSync(summaryPath) && only ? JSON.parse(fs.readFileSync(summaryPath, 'utf8')) : { runs: {} };
summary.at = new Date().toISOString();
try {
  for (const r of RUNS) {
    fs.rmSync(USA, { recursive: true, force: true });
    summary.runs[r.name] = { config: r.config, shots: run(r) };
    console.log(`[widescreen-check] ${r.name}: ${JSON.stringify(summary.runs[r.name].shots)}`);
  }
  fs.writeFileSync(summaryPath, JSON.stringify(summary, null, 1));
  console.log('[widescreen-check] done');
} finally {
  fs.rmSync(USA, { recursive: true, force: true });
  if (hadCard) fs.renameSync(BACKUP, USA);
}
