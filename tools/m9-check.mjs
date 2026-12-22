#!/usr/bin/env node
// M9 check: the opening movie (boot and attract mode), the title screen and a Grand Battle played to its end.
// Two windowed runs of build/native/opga-recomp.exe through tools/run.ps1 on an empty memory card (the dev card folder
// build/native/UserData/USA is moved aside and restored), with OPGA_PAD_ISOLATE=1 so only the scripted input reaches the
// game (a real keyboard or pad at the machine cannot disturb it):
//   movie   boot: memory-card prompt (YES), logos, START: the opening movie movie/oga2op.sfd plays (main.dol names no
//           other: e3demo.sfd is never played); A at 58 s skips it to the title screen; left alone, the title starts
//           its attract mode, which plays the movie again. OPGA_AUDIO_DUMP for both movie windows.
//   battle  Grand Battle > Versus > Single Player, settings # of Wins 1 and Time Limit 60, Luffy against the CPU's pick,
//           random stage; 20 s of attacks, then idle until the round ends (KO or time) and the game returns to the
//           character select. OPGA_TRACE_BATTLE=1 logs the battle timer every second.
// Artifacts in build/logs/m9/: movie.log, battle.log, movie_<s>.png, battle_<s>.png, fidelity_boot.json,
// fidelity_attract.json, summary.json. tools/m9-gate.mjs judges them.
//
// Usage: node tools/m9-check.mjs   (about 7.5 minutes; opens the game window twice)

import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { measure } from './m7-fidelity.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'm9');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const BACKUP = path.join(ROOT, 'build', 'native', 'UserData', 'USA.m9-backup');
const EXE = path.join(ROOT, 'build', 'native', 'opga-recomp.exe');
const FILES = path.join(ROOT, '..', '..', 'data', 'extract', 'files');

const BOOT = ['8:LEFT:0.2', '9:A:0.2', '16:START:0.2', '20:A:0.2', '30:START:0.2'];
const fight = [];
for (let t = 121; t < 141; t += 1.6) fight.push(`${t.toFixed(1)}:RIGHT:0.5`, `${(t + 0.6).toFixed(1)}:A:0.12`, `${(t + 0.9).toFixed(1)}:A:0.12`, `${(t + 1.2).toFixed(1)}:X:0.12`);

export const RUNS = [
  {
    name: 'movie', seconds: 170,
    pad: [...BOOT, '58:A:0.2'].join(';'),
    shots: [38, 42, 46, 50, 54, 64, 72, 120, 128, 136, 144, 152, 160, 166],
    dump: true,
  },
  {
    name: 'battle', seconds: 250,
    pad: [...BOOT, '34:A:0.2', '44:START:0.2',
      '47:DOWN:0.15', '48:A:0.2',                     // main menu -> Grand Battle
      '52:A:0.2', '55:DOWN:0.15', '56:A:0.2',          // Versus -> Single Player
      '60:DOWN:0.15', '61.5:DOWN:0.15', '63:A:0.15', '64.5:DOWN:0.15', '66:A:0.15',    // # of Wins -> 1
      '67.5:DOWN:0.15', '69:A:0.15', '70.5:DOWN:0.15', '72:A:0.15',                    // Time Limit -> 60
      '73.5:UP:0.15', '75:UP:0.15', '76.5:UP:0.15', '78:A:0.2',                        // Proceed!
      '82:A:0.2', '86:A:0.2', '90:A:0.2', '94:A:0.2', '98:START:0.2', '102:A:0.2',     // fighters, supports
      '106:A:0.2', '110:A:0.2', '114:A:0.2',                                           // stage (random), go
      ...fight].join(';'),
    shots: [78, 118, 126, 150, 180, 200, 206, 212, 218, 224, 232, 240, 246],
    env: { OPGA_TRACE_BATTLE: '1' },
  },
];

function run(r) {
  const started = Date.now();
  const dump = path.join(OUT, `${r.name}_audio.raw`);
  fs.rmSync(dump, { force: true });
  const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'), '-Seconds', String(r.seconds), '-ShotAt', r.shots.join(',')], {
    cwd: ROOT, encoding: 'utf8', windowsHide: true,
    env: { ...process.env, OPGA_INPUT_SCRIPT: '', OPGA_TEST_ITD: '', OPGA_HLE_SRAM: '0' /* a mono console: the fidelity references are mono */, OPGA_PAD_ISOLATE: '1', OPGA_PAD_SCRIPT: r.pad,
      OPGA_AUDIO_DUMP: r.dump ? dump : '', OPGA_TRACE_BATTLE: '', ...(r.env ?? {}) },
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  if (p.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log for ${r.name} (exit ${p.status}${p.error ? `, ${p.error.message}` : ''})`);
  }
  fs.copyFileSync(log, path.join(OUT, `${r.name}.log`));
  const shots = [];
  for (const t of r.shots) {
    const src = path.join(ROOT, 'build', 'logs', `run_${t}.png`);
    if (fs.existsSync(src)) { fs.copyFileSync(src, path.join(OUT, `${r.name}_${t}.png`)); shots.push(t); }
  }
  return { dump, shots };
}

function slim(result) {
  const out = structuredClone(result);
  for (const c of Object.values(out.channels)) c.steps = c.steps.map((s) => (s.silent || s.outside ? { t: s.t } : { t: s.t, lag: s.lag, corr: Number(s.corr.toFixed(5)) }));
  return out;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  fs.mkdirSync(OUT, { recursive: true });
  for (const f of fs.readdirSync(OUT)) fs.rmSync(path.join(OUT, f), { force: true, recursive: true });
  if (fs.existsSync(BACKUP)) throw new Error(`${BACKUP} exists: restore or remove it first`);
  const hadCard = fs.existsSync(USA);
  if (hadCard) fs.renameSync(USA, BACKUP);
  const summary = { at: new Date().toISOString(), exe: EXE, exeMtimeMs: fs.statSync(EXE).mtimeMs, runs: {} };
  try {
    for (const r of RUNS) {
      fs.rmSync(USA, { recursive: true, force: true });
      const { dump, shots } = run(r);
      summary.runs[r.name] = { seconds: r.seconds, pad: r.pad, shots, env: r.env ?? {} };
      if (r.dump && fs.existsSync(dump)) {
        const seconds = fs.statSync(dump).size / 128000;
        summary.runs[r.name].dumpSeconds = seconds;
        const sfd = path.join(FILES, 'movie', 'oga2op.sfd');
        fs.writeFileSync(path.join(OUT, 'fidelity_boot.json'), JSON.stringify(slim(measure({ dump, from: 36, to: 56, sfd, ratio: 0x17FA0 })), null, 1));
        // The attract mode's movie: the second time movie/oga2op.sfd is read from offset 0, timed by the status line
        // before it (the movie's sound follows within a second or two).
        let t = 0, starts = 0, attractAt = null;
        for (const line of fs.readFileSync(path.join(OUT, 'movie.log'), 'utf8').split(/\r?\n/)) {
          const m = line.match(/\[opga\] status t=(\d+)s/);
          if (m) t = Number(m[1]);
          if (/dvd read #\d+ \/movie\/oga2op\.sfd off=0x0 /.test(line) && ++starts === 2) { attractAt = t; break; }
        }
        summary.runs[r.name].attractAt = attractAt;
        if (attractAt !== null && attractAt + 8 < seconds) {
          const res = measure({ dump, from: attractAt + 2, to: Math.min(attractAt + 26, seconds - 1), sfd, ratio: 0x17FA0 });
          fs.writeFileSync(path.join(OUT, 'fidelity_attract.json'), JSON.stringify(slim(res), null, 1));
        }
        fs.rmSync(dump, { force: true });
      }
    }
    fs.writeFileSync(path.join(OUT, 'summary.json'), JSON.stringify(summary, null, 1));
    console.log('[m9-check] done');
  } finally {
    fs.rmSync(USA, { recursive: true, force: true });
    if (hadCard) fs.renameSync(BACKUP, USA);
  }
}
