#!/usr/bin/env node
// M8 gate: does the game save to the memory card and load the save back?
//
// Judges the artifacts of tools/m8-check.mjs in build/logs/m8/ (it does not run the game itself):
//   run A (empty card): CARDCreate of "ONE PIECE:GRAND ADVENTURE" (3 blocks), CARDWrite and CARDSetStatus all return 0;
//   card.gci: a valid GameCube GCI of that save (game GOQE, maker AF, file name, 3 blocks, 64 + 3 * 8192 bytes, banner /
//   icon format set, comments inside the file);
//   run B (same card): CARDOpen returns 0 (never -4 "no file") and CARDRead of the whole save returns 0, and the audio
//   is mono (left equals right in every frame), which only the loaded save turns on (the default is Stereo);
//   cardB.gci: run B saved again without touching an option, and the save still says Mono;
//   freshness: the artifacts are newer than build/native/opga-recomp.exe and the CARD sources, so a rebuild needs a new
//   check.
//
// Usage: node tools/m8-gate.mjs [--json]   (exit 0 = M8 finished, 1 = not yet, 2 = error)

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'm8');
const NAME = 'ONE PIECE:GRAND ADVENTURE';
const SOURCES = ['build/native/opga-recomp.exe', 'runtime/src/hle/storage/card_bridge.cpp', 'runtime/src/hle/opga/card.cpp',
  'runtime/src/hle/opga/pad.cpp', 'runtime/src/hle/opga/sound_mode.cpp', 'runtime/src/hle/audio/ax_gc.cpp', 'runtime/src/hle/audio/ax_mix.cpp', 'tools/m8-check.mjs'];

const checks = [];
const check = (name, ok, detail = '') => checks.push({ name, ok: !!ok, detail });

try {
  const read = (f) => (fs.existsSync(path.join(OUT, f)) ? fs.readFileSync(path.join(OUT, f)) : null);
  const logA = read('runA.log')?.toString('utf8') ?? '';
  const logB = read('runB.log')?.toString('utf8') ?? '';
  const gci = read('card.gci');
  const audio = read('runB_audio.json') ? JSON.parse(read('runB_audio.json')) : null;
  const summary = read('summary.json') ? JSON.parse(read('summary.json')) : null;

  check('artifacts present (run tools/m8-check.mjs)', logA && logB && gci && audio && summary);
  check('run A creates the 3-block save', logA.includes(`CARD: create slot A "${NAME}" size 24576 -> 0`));
  check('run A writes it', /CARD: write slot A file \d+ length 24576 -> 0/.test(logA));
  check('run A sets its status (banner, icon, comments)', /CARD: set status slot A file \d+ -> 0/.test(logA));

  if (gci) {
    const h = gci.subarray(0, 64);
    const blocks = h.readUInt16BE(0x38);
    const commentOff = h.readUInt32BE(0x3C);
    check('GCI game / maker GOQE / AF', h.toString('latin1', 0, 4) === 'GOQE' && h.toString('latin1', 4, 6) === 'AF');
    check('GCI file name', h.toString('latin1', 8, 40).replace(/\0.*$/s, '') === NAME);
    check('GCI is 3 blocks and 64 + 3 * 8192 bytes', blocks === 3 && gci.length === 64 + 3 * 8192, `blocks ${blocks}, ${gci.length} bytes`);
    check('GCI has a banner and an icon', h[7] !== 0 && h.readUInt16BE(0x30) !== 0);
    check('GCI comments lie inside the file', commentOff + 64 <= blocks * 8192);
  }

  const openB = [...logB.matchAll(/CARD: open slot A "ONE PIECE:GRAND ADVENTURE" -> (-?\d+)/g)].map((m) => Number(m[1]));
  check('run B opens the save', openB.length > 0 && openB.every((r) => r === 0), `open results ${openB.join(',')}`);
  check('run B reads the whole save', /CARD: read slot A file \d+ length 24576 -> 0/.test(logB));
  check('run B plays in mono (setting loaded from the save)',
    audio && audio.nonSilentFrames > 32000 * 5 && audio.framesLeftDiffersFromRight === 0,
    audio ? `${audio.framesLeftDiffersFromRight}/${audio.nonSilentFrames} frames L != R` : '');

  const gciB = read('cardB.gci');
  const SOUND = 0x40 + 0x2783;  // the Sound option in the GCI: 0 = Stereo, 1 = Mono
  check('run A saves Sound: Mono', gci && gci[SOUND] === 1, gci ? `byte ${gci[SOUND]}` : '');
  check('run B writes the save again', /CARD: write slot A file \d+ length 24576 -> 0/.test(logB));
  check('an unchanged save keeps Sound: Mono', gciB && gciB[SOUND] === 1, gciB ? `byte ${gciB[SOUND]}` : '');

  const art = path.join(OUT, 'summary.json');
  const artTime = fs.existsSync(art) ? fs.statSync(art).mtimeMs : 0;
  const stale = SOURCES.filter((s) => fs.existsSync(path.join(ROOT, s)) && fs.statSync(path.join(ROOT, s)).mtimeMs > artTime);
  check('artifacts newer than the exe and CARD sources', artTime && stale.length === 0, stale.length ? `newer: ${stale.join(', ')}` : '');

  const finished = checks.every((c) => c.ok);
  if (process.argv.includes('--json')) console.log(JSON.stringify({ finished, checks }, null, 1));
  else {
    console.log(`M8 gate: ${finished ? 'FINISHED' : 'not finished'} — ${checks.filter((c) => c.ok).length}/${checks.length} checks pass`);
    for (const c of checks) if (!c.ok) console.log(`  FAIL ${c.name}${c.detail ? ` (${c.detail})` : ''}`);
  }
  process.exit(finished ? 0 : 1);
} catch (e) {
  console.error(`M8 gate error: ${e.message || e}`);
  process.exit(2);
}
