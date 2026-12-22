#!/usr/bin/env node
// M8 check: the game writes its save to the memory card and loads it back on the next boot.
//
// Two windowed runs of build/native/opga-recomp.exe through tools/run.ps1, with scripted controller input:
//   A  empty memory card: answer YES to "cancel load of save data", skip the movie, open Options, set Sound to
//      Mono (the default is Stereo), then Memory Card -> Save -> "Save data?" YES -> "OK to save game data on
//      Memory Card in Slot A?" YES. The game must CARDCreate / CARDWrite / CARDSetStatus its 3-block save.
//   B  the same card: the game must CARDOpen and CARDRead the save at boot (no "no game data" prompt) and play in
//      mono, which only the loaded save can turn on. Then Options -> Memory Card -> Save with nothing changed: the
//      save must still say Mono (hle/opga/sound_mode.cpp; the player report "stereo turns into mono when saving").
// Artifacts go to build/logs/m8/ (runA.log, runB.log, card.gci, runB_audio.json, summary.json); tools/m8-gate.mjs
// judges them. The dev user-data card folder (build/native/UserData/USA) is moved aside and restored afterwards.
//
// Usage: node tools/m8-check.mjs   (about 2.5 minutes; opens the game window twice)

import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'm8');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const CARD = path.join(USA, 'Card A');
const BACKUP = path.join(ROOT, 'build', 'native', 'UserData', 'USA.m8-backup');
const EXE = path.join(ROOT, 'build', 'native', 'opga-recomp.exe');

// Script times count from the game's first PADRead.
const SCRIPT_A = [
  '8:LEFT:0.2', '9:A:0.2',                              // no save: "Cancel load of save data?" -> YES
  '16:START:0.2', '20:A:0.2', '30:START:0.2', '34:A:0.2', // logos, opening movie skipped
  '44:START:0.2',                                       // title -> main menu
  '47:DOWN:0.15', '48:DOWN:0.15', '49:DOWN:0.15', '50:DOWN:0.15', '52:A:0.2', // -> Options
  '54:DOWN:0.15', '55:A:0.2', '56.2:UP:0.15', '56.8:A:0.2',                   // Sound -> Mono
  '58:DOWN:0.15', '58.6:DOWN:0.15', '59.2:DOWN:0.15', '59.8:DOWN:0.15', '61:A:0.2', // -> Memory Card
  '63.5:A:0.2',                                         // Save
  '65.5:LEFT:0.15', '66.1:A:0.2',                       // "Save data?" -> YES
  '68.5:LEFT:0.15', '69.1:A:0.2',                       // "OK to save game data on Memory Card in Slot A?" -> YES
].join(';');

// With a save: title, main menu, Options -> Memory Card -> Save, both questions YES; no option is touched.
const SCRIPT_B = [
  '12:START:0.2', '24:A:0.2', '27:A:0.2', '30:A:0.2',
  '40:DOWN:0.15', '40.7:DOWN:0.15', '41.4:DOWN:0.15', '42.1:DOWN:0.15', '43.5:A:0.2',
  '46:DOWN:0.15', '46.7:DOWN:0.15', '47.4:DOWN:0.15', '48.1:DOWN:0.15', '48.8:DOWN:0.15', '50:A:0.2', '52.5:A:0.2',
  '54.5:LEFT:0.15', '55.1:A:0.2', '57.5:LEFT:0.15', '58.1:A:0.2',
].join(';');

function run(seconds, script, env = {}) {
  const started = Date.now();
  const r = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'), '-Seconds', String(seconds)], {
    cwd: ROOT, encoding: 'utf8', env: { ...process.env, OPGA_TRACE_NATIVE: '1', OPGA_PAD_ISOLATE: '1', OPGA_PAD_SCRIPT: script, ...env }, windowsHide: true,
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  // run.ps1 exits 3 when another instance runs, and its log would then be the previous run's: never judge that.
  if (r.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log (exit ${r.status}${r.error ? `, ${r.error.message}` : ''})`);
  }
  return fs.readFileSync(log, 'utf8');
}

fs.mkdirSync(OUT, { recursive: true });
for (const f of fs.readdirSync(OUT)) fs.rmSync(path.join(OUT, f), { force: true, recursive: true });
if (fs.existsSync(BACKUP)) throw new Error(`${BACKUP} exists: restore or remove it first`);
const hadCard = fs.existsSync(USA);
if (hadCard) fs.renameSync(USA, BACKUP);
try {
  const logA = run(80, SCRIPT_A);
  fs.writeFileSync(path.join(OUT, 'runA.log'), logA);
  const gci = fs.existsSync(CARD) ? fs.readdirSync(CARD).filter((f) => f.endsWith('.gci')) : [];
  if (gci.length) fs.copyFileSync(path.join(CARD, gci[0]), path.join(OUT, 'card.gci'));

  const raw = path.join(OUT, 'runB_audio.raw');
  const logB = run(66, SCRIPT_B, { OPGA_AUDIO_DUMP: raw });
  if (gci.length) fs.copyFileSync(path.join(CARD, gci[0]), path.join(OUT, 'cardB.gci'));
  fs.writeFileSync(path.join(OUT, 'runB.log'), logB);
  let frames = 0, differ = 0;
  if (fs.existsSync(raw)) {
    const buf = fs.readFileSync(raw);
    for (let i = 0; i + 3 < buf.length; i += 4) {
      const l = buf.readInt16LE(i), rr = buf.readInt16LE(i + 2);
      if (l !== 0 || rr !== 0) { frames++; if (l !== rr) differ++; }
    }
    fs.rmSync(raw);
  }
  fs.writeFileSync(path.join(OUT, 'runB_audio.json'), JSON.stringify({ nonSilentFrames: frames, framesLeftDiffersFromRight: differ }, null, 1));
  fs.writeFileSync(path.join(OUT, 'summary.json'), JSON.stringify({ at: new Date().toISOString(), exe: EXE, exeMtimeMs: fs.statSync(EXE).mtimeMs, gciFiles: gci }, null, 1));
  console.log(`[m8-check] run A card files: ${gci.join(', ') || 'none'}; run B stereo frames ${differ}/${frames}`);
} finally {
  fs.rmSync(USA, { recursive: true, force: true });
  if (hadCard) fs.renameSync(BACKUP, USA);
}
