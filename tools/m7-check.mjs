#!/usr/bin/env node
// M7 check: the game's audio, measured. Three headless runs of build/native/opga-recomp.exe through tools/run.ps1 on an
// empty memory card (the dev card folder build/native/UserData/USA is moved aside and restored), each with
// OPGA_AUDIO_DUMP (what reaches SDL: raw S16LE stereo, 32 kHz):
//   1  play: the memory-card prompt, the logos, the whole start of the opening movie (oga2op.sfd), A at 72 s, then the
//      title screen's two streams (bgm_title.adx and bgm_titlefx.adx, fitted together). Music volume 0.5. Judged: the movie's and the title music's audio against an
//      independent decode of the disc data (tools/m7-fidelity.mjs), the host queue (rate, drops, gaps), the AX frame
//      rate, the music category's peak under its 0.5 volume.
//   2  itd: to the main menu and up / down through it (menu sounds), music and voices at 0, OPGA_TEST_ITD=0,32 (every
//      effects voice with left shift 0, right shift 32). Judged: the right channel lags the left by 32 samples, the
//      mixer counts ITD voice-milliseconds, music and voices stay silent.
//   3  voices: Grand Adventure to the Sea Map (the captain's spoken line from eventeng.afs), music and effects at 0.
//      Judged: the spoken clip against its disc decode; music and effects silent.
// Artifacts in build/logs/m7/: run<N>.log, run<N>_audio.raw (deleted after measuring unless --keep), fidelity_*.json,
// summary.json. tools/m7-gate.mjs judges them.
//
// Usage: node tools/m7-check.mjs [--keep]   (about 5 minutes)

import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { measure, measureMix } from './m7-fidelity.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'm7');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const BACKUP = path.join(ROOT, 'build', 'native', 'UserData', 'USA.m7-backup');
const EXE = path.join(ROOT, 'build', 'native', 'opga-recomp.exe');
const FILES = path.join(ROOT, '..', '..', 'data', 'extract', 'files');
const keep = process.argv.includes('--keep');

const BOOT = ['8:LEFT:0.2', '9:A:0.2', '16:START:0.2', '20:A:0.2', '30:START:0.2'];  // prompt -> YES, logos, START: movie
export const RUNS = [
  {
    name: 'run1', seconds: 108,
    pad: [...BOOT, '72:A:0.2'].join(';'),             // the movie plays from about 33 s; A at 72 s skips to the title
    config: '[audio]\nmusic_volume = 0.5\nsound_effects_volume = 1.0\nvoices_volume = 1.0',
  },
  {
    name: 'run2', seconds: 62,
    pad: [...BOOT, '34:A:0.2', '44:START:0.2', '48:DOWN:0.15', '49:DOWN:0.15', '50:DOWN:0.15', '51:DOWN:0.15',
      '52:UP:0.15', '53:UP:0.15', '54:UP:0.15', '55:UP:0.15', '56:DOWN:0.15', '57:UP:0.15', '58:DOWN:0.15', '59:UP:0.15'].join(';'),
    config: '[audio]\nmusic_volume = 0.0\nsound_effects_volume = 1.0\nvoices_volume = 0.0',
    env: { OPGA_TEST_ITD: '0,32' },
  },
  {
    name: 'run3', seconds: 96,
    pad: [...BOOT, '34:A:0.2', '44:START:0.2', '48:A:0.2', '52:A:0.2', '56:A:0.2', '60:A:0.2', '64:A:0.2', '68:A:0.2',
      '72:A:0.2', '76:A:0.2', '80:UP:1.5', '83:A:0.2', '87:A:0.2', '91:A:0.2'].join(';'),
    config: '[audio]\nmusic_volume = 0.0\nsound_effects_volume = 0.0\nvoices_volume = 1.0',
  },
];

function run(r) {
  const started = Date.now();
  const dump = path.join(OUT, `${r.name}_audio.raw`);
  fs.rmSync(dump, { force: true });
  const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'), '-Seconds', String(r.seconds), '-Headless', '-ConfigExtra', r.config], {
    cwd: ROOT, encoding: 'utf8', windowsHide: true,
    env: { ...process.env, OPGA_INPUT_SCRIPT: '', OPGA_TEST_ITD: '', OPGA_HLE_SRAM: '0' /* a mono console: the fidelity references are mono */, OPGA_PAD_ISOLATE: '1', OPGA_PAD_SCRIPT: r.pad, OPGA_AUDIO_DUMP: dump, ...(r.env ?? {}) },
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  if (p.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log for ${r.name} (exit ${p.status}${p.error ? `, ${p.error.message}` : ''})`);
  }
  fs.copyFileSync(log, path.join(OUT, `${r.name}.log`));
  return dump;
}

function lrLag(dump, from, to, maxLag = 64) {
  const raw = fs.readFileSync(dump);
  const a = Math.floor(from * 32000), b = Math.min(Math.floor(to * 32000), raw.length / 4);
  const L = new Float64Array(b - a), R = new Float64Array(b - a);
  for (let i = a; i < b; i++) { L[i - a] = raw.readInt16LE(i * 4); R[i - a] = raw.readInt16LE(i * 4 + 2); }
  let best = { lag: 0, corr: -2 };
  for (let lag = -maxLag; lag <= maxLag; lag++) {
    let sab = 0, saa = 0, sbb = 0;
    for (let i = maxLag; i < L.length - maxLag; i++) { const x = L[i - lag], y = R[i]; sab += x * y; saa += x * x; sbb += y * y; }
    const c = saa > 0 && sbb > 0 ? sab / Math.sqrt(saa * sbb) : 0;
    if (c > best.corr) best = { lag, corr: c };
  }
  let energy = 0;
  for (let i = 0; i < L.length; i++) energy += L[i] * L[i];
  return { ...best, rms: Math.sqrt(energy / Math.max(1, L.length)) };
}

function slimmed(result) {
  const out = structuredClone(result);
  for (const c of Object.values(out.channels)) {
    c.steps = c.steps.map((s) => (s.silent || s.outside ? { t: s.t, ...(s.silent ? { silent: true } : { outside: true }) }
      : { t: s.t, lag: s.lag, corr: Number(s.corr.toFixed(5)), ...(s.g1 !== undefined ? { g1: Number(s.g1.toFixed(3)), g2: Number(s.g2.toFixed(3)) } : {}) }));
    if (c.single) delete c.single.steps;
  }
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
      const dump = run(r);
      const bytes = fs.existsSync(dump) ? fs.statSync(dump).size : 0;
      summary.runs[r.name] = { seconds: r.seconds, pad: r.pad, config: r.config, env: r.env ?? {}, dumpSeconds: bytes / 128000 };
      if (r.name === 'run1') {
        // The movie: dump seconds 36-68; the title music: 76 s to the end (minus 2 s).
        const movie = measure({ dump, from: 36, to: 68, sfd: path.join(FILES, 'movie', 'oga2op.sfd'), ratio: 0x17FA0 });
        // The title screen plays bgm_title (stream slot 0) and bgm_titlefx (slot 1) together: fitted as a mix.
        const title = measureMix({ dump, from: 76, to: bytes / 128000 - 2, afs: path.join(FILES, 'oga_bgm.afs'), entries: ['bgm_title.adx', 'bgm_titlefx.adx'] });
        fs.writeFileSync(path.join(OUT, 'fidelity_movie.json'), JSON.stringify(slimmed(movie), null, 1));
        fs.writeFileSync(path.join(OUT, 'fidelity_title.json'), JSON.stringify(slimmed(title), null, 1));
      }
      if (r.name === 'run2') {
        // Menu sounds between 46 s and the end: the right channel against the left.
        summary.runs.run2.lr = lrLag(dump, 46, bytes / 128000 - 1);
      }
      if (r.name === 'run3') {
        // The spoken clip: the eventeng.afs entry the log names ("slot N file 0xAxxx").
        const log = fs.readFileSync(path.join(OUT, 'run3.log'), 'utf8');
        const m = log.match(/-> voices \(stream: slot \d+ file 0x(A[0-9A-F]{3})\)/);
        summary.runs.run3.clipFileId = m ? `0x${m[1]}` : null;
        if (m) {
          const index = parseInt(m[1], 16) - 0xA000;
          const clip = measure({ dump, from: 60, to: bytes / 128000 - 1, afs: path.join(FILES, 'eventeng.afs'), index });
          clip.index = index;
          fs.writeFileSync(path.join(OUT, 'fidelity_voice.json'), JSON.stringify(slimmed(clip), null, 1));
        }
      }
      if (!keep) fs.rmSync(dump, { force: true });
    }
    fs.writeFileSync(path.join(OUT, 'summary.json'), JSON.stringify(summary, null, 1));
    console.log('[m7-check] done');
  } finally {
    fs.rmSync(USA, { recursive: true, force: true });
    if (hadCard) fs.renameSync(BACKUP, USA);
  }
}
