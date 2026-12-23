#!/usr/bin/env node
// M7 gate: judges the artifacts of tools/m7-check.mjs (build/logs/m7/) and the audio sources. Exit 0 when every check
// passes. Run node tools/m7-check.mjs first (again after any rebuild).

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'm7');
const EXE = path.join(ROOT, 'build', 'native', 'opga-recomp.exe');
const results = [];
const check = (name, ok, detail = '') => results.push({ name, ok: !!ok, detail });
const read = (p) => (fs.existsSync(p) ? fs.readFileSync(p, 'utf8') : '');
const json = (p) => { try { return JSON.parse(read(p)); } catch { return null; } };
const mtime = (p) => (fs.existsSync(p) ? fs.statSync(p).mtimeMs : 0);
const src = (p) => path.join(ROOT, 'runtime', p);

// --- freshness -----------------------------------------------------------------------------------------------------
const summary = json(path.join(OUT, 'summary.json'));
const sources = ['src/hle/audio/ax_gc.cpp', 'src/hle/audio/ax_gc_itd.h', 'src/audio_categories.cpp', 'include/audio_categories.h',
  'src/audio_backend.cpp', 'src/settings_overlay.cpp', 'include/runtime_config.h'].map(src);
check('m7-check artifacts exist', summary && ['run1', 'run2', 'run3'].every((r) => fs.existsSync(path.join(OUT, `${r}.log`))), 'run node tools/m7-check.mjs');
check('exe is newer than the audio sources', sources.every((s) => mtime(EXE) >= mtime(s)), 'rebuild: tools/build.ps1 -Stage compile');
check('artifacts are from the current exe and check scripts', summary && summary.exeMtimeMs === mtime(EXE) &&
  ['m7-check.mjs', 'm7-fidelity.mjs'].every((t) => mtime(path.join(OUT, 'summary.json')) >= mtime(path.join(ROOT, 'tools', t))), 're-run node tools/m7-check.mjs');

const logs = Object.fromEntries(['run1', 'run2', 'run3'].map((r) => [r, read(path.join(OUT, `${r}.log`))]));
const num = (s) => Number(s);

// --- fidelity against the disc -------------------------------------------------------------------------------------
const movie = json(path.join(OUT, 'fidelity_movie.json'))?.channels?.mono;
check('opening movie audio = independent decode of oga2op.sfd at the AX ratio 0x17FA0 (pitch, no gaps)',
  movie && movie.windows >= 50 && movie.medianCorr >= 0.99 && movie.minCorr >= 0.98 && movie.lagJumps === 0 && Math.abs(movie.driftSamplesPerSecond) < 0.05,
  movie ? `windows ${movie.windows}, corr median ${movie.medianCorr.toFixed(4)} min ${movie.minCorr.toFixed(4)}, lag jumps ${movie.lagJumps}, drift ${movie.driftSamplesPerSecond.toFixed(3)}/s` : 'missing');
const titleRes = json(path.join(OUT, 'fidelity_title.json'));
const title = titleRes?.channels?.mix;
check('title screen = independent decode of bgm_title + bgm_titlefx (fitted mix; pitch, no gaps)',
  title && title.windows >= 40 && title.medianCorr >= 0.99 && title.minCorr >= 0.98 && title.single.lagJumps === 0 &&
  Math.abs(title.single.driftSamplesPerSecond) < 0.05 && titleRes.alignCorr1 > 0.99 && titleRes.alignCorr2 > 0.9,
  title ? `windows ${title.windows}, corr median ${title.medianCorr.toFixed(4)} min ${title.minCorr.toFixed(4)}, bgm_title lag jumps ${title.single.lagJumps}, drift ${title.single.driftSamplesPerSecond.toFixed(3)}/s, align ${titleRes.alignCorr1.toFixed(4)} / ${titleRes.alignCorr2?.toFixed(4)}` : 'missing');
const voiceRes = json(path.join(OUT, 'fidelity_voice.json'));
const voice = voiceRes?.channels?.mono;
check('spoken clip = independent decode of its eventeng.afs entry (pitch, no gaps)',
  voice && voice.windows >= 2 && voice.medianCorr >= 0.99 && voice.minCorr >= 0.98 && voice.lagJumps === 0,
  voice ? `${summary?.runs?.run3?.clipFileId} (#${voiceRes.index}): windows ${voice.windows}, corr median ${voice.medianCorr.toFixed(4)} min ${voice.minCorr.toFixed(4)}, lag jumps ${voice.lagJumps}` : 'missing');

// --- host output: rate, drops, gaps --------------------------------------------------------------------------------
for (const [r, log] of Object.entries(logs)) {
  const q = [...log.matchAll(/audio: host queue t=([\d.]+) frames=(\d+) rate=([\d.]+) dropped=(\d+) starved=(\d+)/g)];
  const last = q[q.length - 1];
  check(`${r}: host output at 32 kHz with no dropped blocks and no gaps`,
    last && num(last[1]) >= 40 && Math.abs(num(last[3]) - 32000) < 160 && num(last[4]) === 0 && num(last[5]) === 0,
    last ? `t ${last[1]} s, rate ${last[3]} Hz, dropped ${last[4]}, starved ${last[5]}` : 'no host queue lines');
  const ax = [...log.matchAll(/AX\(GC\): (\d+) frames, \d+ PBs, \d+ voice-ms, peak \d+, itd voice-ms (\d+)/g)];
  const axFrames = ax.length ? num(ax[ax.length - 1][1]) : 0;
  // The two counters are logged at different moments (every 200 AX frames, every 5 s of host output): they may differ by
  // up to one host interval (5 s = 160,000 frames), never by a drift.
  check(`${r}: the mixer made one 5 ms frame per 160 output samples`, last && axFrames > 0 && Math.abs(axFrames * 160 - num(last[2])) <= 160000,
    `AX frames ${axFrames} x 160 = ${axFrames * 160}, host frames ${last ? last[2] : '?'}`);
}

// --- initial time delay --------------------------------------------------------------------------------------------
const lr = summary?.runs?.run2?.lr;
check('ITD (run 2, OPGA_TEST_ITD=0,32): the right channel lags the left by 32 samples', lr && lr.lag === 32 && lr.corr > 0.99 && lr.rms > 30,
  lr ? `lag ${lr.lag}, corr ${lr.corr.toFixed(5)}, rms ${lr.rms.toFixed(1)}` : 'missing');
const itdMs = (log) => { const m = [...log.matchAll(/itd voice-ms (\d+)/g)]; return m.length ? num(m[m.length - 1][1]) : -1; };
check('ITD (run 2): the mixer ran the delay on the effects voices', itdMs(logs.run2) > 0, `itd voice-ms ${itdMs(logs.run2)}`);
check('ITD without the test switch: counted (the game turns it on only from sound-bank macros)', itdMs(logs.run1) >= 0 && itdMs(logs.run3) >= 0,
  `run 1 ${itdMs(logs.run1)}, run 3 ${itdMs(logs.run3)} voice-ms`);

// --- categories ----------------------------------------------------------------------------------------------------
const peaks = (log) => {
  const m = [...log.matchAll(/categories music (\d+) effects (\d+) voices (\d+)/g)];
  return { music: Math.max(0, ...m.map((x) => num(x[1]))), effects: Math.max(0, ...m.map((x) => num(x[2]))), voices: Math.max(0, ...m.map((x) => num(x[3]))) };
};
const p1 = peaks(logs.run1), p2 = peaks(logs.run2), p3 = peaks(logs.run3);
check('Music slider at 0.5 (run 1): music peaks at half scale', p1.music >= 8000 && p1.music <= 16384 + 64, `music peak ${p1.music}`);
check('Music and Voices at 0 (run 2): silent; Sound Effects at 1: audible', p2.music === 0 && p2.voices === 0 && p2.effects > 1000, JSON.stringify(p2));
check('Music and Sound Effects at 0 (run 3): silent; Voices at 1: audible', p3.music === 0 && p3.effects === 0 && p3.voices > 1000, JSON.stringify(p3));
check('classification: title BGM (oga_bgm.afs 0x80BD = bgm_title) and the movie are Music, menu sounds Effects',
  /-> music \(stream: slot 0 file 0x80BD\)/.test(logs.run1) && /-> music \(stream: movie\)/.test(logs.run1) && /-> effects \(synth voice \d+: fx\)/.test(logs.run2));
check('classification: the eventeng.afs spoken clip is Voices', /-> voices \(stream: slot \d+ file 0xA[0-9A-F]{3}\)/.test(logs.run3));

// --- sources -------------------------------------------------------------------------------------------------------
const ax = read(src('src/hle/audio/ax_gc.cpp'));
check('ax_gc.cpp runs the ITD kernel and the category gain', /AxGcItd::Process\(/.test(ax) && /AudioCategories::GainQ15\(/.test(ax) && /ClassifyVoice\(/.test(ax) && /FindVoiceClass\(/.test(ax));
const leftovers = [];
for (const dir of ['src', 'include']) {
  const walk = (d) => { for (const e of fs.readdirSync(d, { withFileTypes: true })) { const f = path.join(d, e.name); if (e.isDirectory()) walk(f); else if (/\.(cpp|h|hpp|mm)$/.test(e.name) && /MusicAttenuation|ui_volume|attenuate_music|external_audio/.test(read(f))) leftovers.push(path.relative(ROOT, f)); } };
  walk(src(dir));
}
check('no leftover UI volume / external-media code', leftovers.length === 0, leftovers.join(', '));
const overlay = read(src('src/settings_overlay.cpp'));
check('settings page: Music, Sound Effects, Voices sliders; no UI slider', /SliderInt\("Music"/.test(overlay) && /SliderInt\("Sound Effects"/.test(overlay) && /SliderInt\("Voices"/.test(overlay) && !/SliderInt\("UI"/.test(overlay));
const status = read(path.join(ROOT, 'STATUS.md'));
const m7 = status.split(/\r?\n/).find((l) => /^\|\s*M7\s*\|/.test(l)) || '';
check('STATUS.md M7 row is done', /\|\s*done\s*\|/.test(m7), m7.slice(0, 120));

let failed = 0;
for (const r of results) {
  if (!r.ok) failed++;
  console.log(`${r.ok ? 'PASS' : 'FAIL'}  ${r.name}${r.detail ? `  (${r.detail})` : ''}`);
}
console.log(`[m7-gate] ${results.length - failed}/${results.length} checks pass`);
process.exit(failed ? 1 : 0);
