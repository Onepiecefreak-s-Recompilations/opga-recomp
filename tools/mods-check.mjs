#!/usr/bin/env node
// Mod loader check (mod system phase 1 step 2, docs/mod-system-phase1.md): runs the runtime with --mods-check on the
// fixtures of runtime/tests/mods and checks the exit code, Logs/mods-report.md and the set cache Cache/mods/<hash>.
//
//   node tools/mods-check.mjs [exe]      (default build/native/opga-recomp.exe)
//
// Every case gets its own portable-style root under the temp directory (<root>/portable.txt, <root>/UserData with a
// Config.toml that sets [paths] mods_root = "../mods" and [mods] enabled, <root>/mods with copies of the fixtures). The
// runtime is pointed at that UserData with OPGA_TEST_USER_DATA_DIR (runtime_config.h), since the portable marker is
// searched from the executable's folder: build/native/UserData (the dev memory card) is never touched. --mods-check
// starts neither aurora nor the game, so a case must end within 30 s, print the report path and write no crash
// artifacts. The temp roots are deleted at the end unless a case failed.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const EXE = path.resolve(process.argv[2] ?? path.join(ROOT, 'build', 'native', 'opga-recomp.exe'));
const FIXTURES = path.join(ROOT, 'runtime', 'tests', 'mods');
const BASE = fs.mkdtempSync(path.join(os.tmpdir(), 'opga-mods-check-'));
const FORBID = [/Structured exception/, /crash artifacts written/, /DUMPING CPU STATE/, /terminate called/,
  /graphics backend:/, /\[aurora/, /SystemBridge/];
const HASH = /^[0-9a-f]{16}$/;

if (!fs.existsSync(EXE)) {
  console.error(`mods-check: ${EXE} does not exist (build first: build/all.ps1 build)`);
  process.exit(2);
}

// A temp root with the fixture cases copied into its mods folder and a Config.toml with `enabled` (null: no key).
function makeRoot(name, cases, enabled, extraToml = '') {
  const root = path.join(BASE, name);
  const userData = path.join(root, 'UserData');
  const mods = path.join(root, 'mods');
  fs.mkdirSync(userData, { recursive: true });
  fs.mkdirSync(mods, { recursive: true });
  fs.writeFileSync(path.join(root, 'portable.txt'), 'One Piece: Grand Recompilation portable root (tools/mods-check.mjs)\n');
  for (const c of cases) fs.cpSync(path.join(FIXTURES, c), mods, { recursive: true });
  setEnabled(userData, enabled, extraToml);
  return { root, userData, mods };
}

function setEnabled(userData, enabled, extraToml = '') {
  const list = enabled === null ? '' : `enabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n`;
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `[mods]\ndisabled = []\n${list}\n[paths]\nmods_root = "../mods"\n${extraToml}`);
}

function run(userData, args = []) {
  const logs = path.join(userData, 'Logs');
  const before = new Set(fs.existsSync(logs) ? fs.readdirSync(logs) : []);
  const started = Date.now();
  const r = spawnSync(EXE, ['--mods-check', ...args], {
    cwd: path.dirname(EXE), encoding: 'utf8', timeout: 30000, killSignal: 'SIGKILL',
    env: { ...process.env, OPGA_TEST_USER_DATA_DIR: userData },
  });
  const output = `${r.stdout ?? ''}${r.stderr ?? ''}`;
  const reportPath = path.join(logs, 'mods-report.md');
  const report = fs.existsSync(reportPath) ? fs.readFileSync(reportPath, 'utf8') : '';
  const freshRuns = (fs.existsSync(logs) ? fs.readdirSync(logs) : []).filter((n) => n.startsWith('run_') && !before.has(n));
  return { r, output, report, reportPath, freshRuns, logs, seconds: (Date.now() - started) / 1000 };
}

const setFolders = (userData) => {
  const cache = path.join(userData, 'Cache', 'mods');
  return fs.existsSync(cache) ? fs.readdirSync(cache).filter((n) => HASH.test(n)).sort() : null;
};
const setHashOf = (report) => (report.match(/^- Set hash: `([0-9a-f]{16})`$/m) ?? [])[1];

// The checks every --mods-check run must pass.
function common(res, expectStatus, problems) {
  if (res.r.error && res.r.error.code === 'ETIMEDOUT') problems.push('still running after 30 s (killed)');
  else if (res.r.status !== expectStatus) problems.push(`exit code ${res.r.status ?? res.r.signal}, expected ${expectStatus}`);
  const printed = res.output.match(/^mods-check: report (.+)$/m);
  if (!printed) problems.push('no "mods-check: report <path>" line');
  else if (path.resolve(printed[1].trim()) !== path.resolve(res.reportPath)) problems.push(`printed report path ${printed[1]} is not ${res.reportPath}`);
  if (!res.report.startsWith('# Mod report\n')) problems.push('Logs/mods-report.md missing or without its title');
  for (const section of ['## Bundled mods', '## User mods', '## Load order', '## File overrides', '## Errors and warnings', '## Notes']) {
    if (!res.report.includes(`\n${section}\n`)) problems.push(`report has no "${section}"`);
  }
  if (!/^\[mods\] user mods in /m.test(res.output)) problems.push('no [mods] summary on stderr');
  for (const f of FORBID) if (f.test(res.output)) problems.push(`output has ${f}`);
  for (const runDir of res.freshRuns) {
    const extra = fs.readdirSync(path.join(res.logs, runDir)).filter((n) => n !== 'console.log');
    if (extra.length) problems.push(`crash artifacts in ${runDir}: ${extra.join(', ')}`);
  }
}

const expectRow = (report, id, state, problems, reason) => {
  const row = report.split('\n').find((l) => l.startsWith(`| \`${id}\` |`));
  if (!row) { problems.push(`no report row for ${id}`); return; }
  const cells = row.split(' | ');
  if (cells[3] !== state) problems.push(`${id} is "${cells[3]}", expected ${state}`);
  if (reason && !reason.test(row)) problems.push(`${id}'s row has no ${reason}: ${row}`);
};

const CASES = [];
const test = (name, fn) => CASES.push({ name, fn });

test('nothing enabled: exit 0, the mod is new, no set and no cache folder', () => {
  const p = [];
  const { userData } = makeRoot('nothing', ['good'], null);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'good-mod', 'new', p);
  if (!res.report.includes('- Set hash: none (no user mod is on)')) p.push('a set hash without a mod on');
  if (!res.report.includes('- Result: no user mod is enabled')) p.push('no "no user mod is enabled" result');
  if (setFolders(userData) !== null) p.push('Cache/mods was created');
  return [p, res];
});

test('good mod: exit 0, on, set hash, Cache/mods/<hash>/set.toml', () => {
  const p = [];
  const { userData, mods } = makeRoot('good', ['good'], ['good-mod']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'good-mod', 'on', p);
  const hash = setHashOf(res.report);
  if (!hash) p.push('no set hash in the report');
  else {
    const setToml = path.join(userData, 'Cache', 'mods', hash, 'set.toml');
    if (!fs.existsSync(setToml)) p.push(`no ${setToml}`);
    else if (!/id = "good-mod"\nversion = "1\.0\.0"/.test(fs.readFileSync(setToml, 'utf8'))) p.push('set.toml has no good-mod 1.0.0');
  }
  if (!res.report.includes(`- Mods root: \`${path.resolve(mods)}\``)) p.push('the mods root is not [paths] mods_root resolved against Config.toml');
  if (!/^1\. `good-mod` 1\.0\.0 - /m.test(res.report)) p.push('load order is not good-mod');
  if (!/\| `cheats-menu` \| [^|]+ \| on \|/.test(res.report)) p.push('bundled cheats-menu not listed on');
  return [p, res];
});

test('dependent pair: exit 0, the dependency loads first', () => {
  const p = [];
  const { userData } = makeRoot('pair', ['dependent-pair'], ['addon-mod', 'base-lib']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'addon-mod', 'on', p);
  expectRow(res.report, 'base-lib', 'on', p);
  if (!/^1\. `base-lib` 1\.2\.0 - .*\n2\. `addon-mod` 0\.3\.0 - /m.test(res.report)) p.push('load order is not base-lib, addon-mod');
  return [p, res];
});

for (const [fixture, ids, state, reason] of [
  ['bad-manifest', ['broken-mod'], 'error', /mod\.toml/],
  ['wrong-api', ['future-mod'], 'error', /needs mod API 2/],
  ['missing-dependency', ['needy-mod'], 'off', /missing dependency 'absent-mod'/],
  ['cycle', ['cycle-a', 'cycle-b'], 'off', /load-order cycle/],
  ['conflict', ['conflict-a', 'conflict-b'], 'off', /conflicts with/],
  ['id-mismatch', ['folder-name'], 'error', /is not named after mod\.id 'other-id'/],
  ['archive', ['packed-mod'], 'error', /archive mods are not supported yet/],
]) {
  test(`${fixture}: exit 1, ${ids.join(' and ')} ${state}`, () => {
    const p = [];
    const { userData } = makeRoot(fixture, [fixture], ids);
    const res = run(userData);
    common(res, 1, p);
    for (const id of ids) expectRow(res.report, id, state, p, reason);
    if (!/- \*\*error\*\* /.test(res.report)) p.push('no error line in the report');
    if (!res.report.includes('- Set hash: none')) p.push('a set hash although no mod is on');
    if (setFolders(userData) !== null) p.push('Cache/mods was created without a set');
    return [p, res];
  });
}

test('every fixture in one folder, only good ones enabled: exit 0', () => {
  const p = [];
  const all = fs.readdirSync(FIXTURES).filter((n) => fs.statSync(path.join(FIXTURES, n)).isDirectory());
  const { userData } = makeRoot('all', all, ['good-mod', 'base-lib', 'addon-mod']);
  const res = run(userData);
  common(res, 0, p);
  for (const id of ['good-mod', 'base-lib', 'addon-mod']) expectRow(res.report, id, 'on', p);
  expectRow(res.report, 'broken-mod', 'error', p);
  expectRow(res.report, 'conflict-a', 'new', p);
  return [p, res];
});

test('an enabled id with no folder: exit 1', () => {
  const p = [];
  const { userData } = makeRoot('gone', ['good'], ['good-mod', 'gone-mod']);
  const res = run(userData);
  common(res, 1, p);
  if (!res.report.includes('Enabled, but not in the mods folder: `gone-mod`.')) p.push('gone-mod not listed as missing');
  return [p, res];
});

test('--disable-mod: bundled off, a user mod id ignored with a warning', () => {
  const p = [];
  const { userData } = makeRoot('disable', ['good'], ['good-mod']);
  const res = run(userData, ['--disable-mod', 'cheats-menu', '--disable-mod=good-mod']);
  common(res, 0, p);
  if (!/\| `cheats-menu` \| [^|]+ \| off \|/.test(res.report)) p.push('cheats-menu is not off');
  expectRow(res.report, 'good-mod', 'on', p);
  if (!/- \*\*warning\*\* `good-mod`: \[mods\] disabled \/ --disable-mod names the user mod 'good-mod'/.test(res.report)) p.push('no warning for the user mod id');
  return [p, res];
});

test('set cache: the current set and the two most recent others are kept', () => {
  const p = [];
  const { userData } = makeRoot('cache', ['good', 'dependent-pair'], null);
  const keep = path.join(userData, 'Cache', 'mods', 'not-a-set');
  fs.mkdirSync(keep, { recursive: true });
  const sets = [['good-mod'], ['base-lib'], ['base-lib', 'addon-mod'], ['good-mod', 'base-lib']];
  const hashes = [];
  let res;
  for (const enabled of sets) {
    setEnabled(userData, enabled);
    res = run(userData);
    common(res, 0, p);
    const hash = setHashOf(res.report);
    if (!hash) { p.push(`no set hash for ${enabled}`); return [p, res]; }
    hashes.push(hash);
  }
  if (new Set(hashes).size !== hashes.length) p.push(`set hashes repeat: ${hashes}`);
  const expected = hashes.slice(1).sort();
  const found = setFolders(userData);
  if (JSON.stringify(found) !== JSON.stringify(expected)) p.push(`set folders ${found}, expected ${expected} (the first set pruned)`);
  if (!fs.existsSync(keep)) p.push('a folder not named like a set hash was deleted');
  // Back to the pruned first set: it is made again, and the least recently used of the others (set 2) goes.
  setEnabled(userData, sets[0]);
  res = run(userData);
  common(res, 0, p);
  if (setHashOf(res.report) !== hashes[0]) p.push(`set 1 again has hash ${setHashOf(res.report)}, expected ${hashes[0]}`);
  const again = setFolders(userData);
  const expectedAgain = [hashes[0], hashes[2], hashes[3]].sort();
  if (JSON.stringify(again) !== JSON.stringify(expectedAgain)) p.push(`after set 1 again: ${again}, expected ${expectedAgain}`);
  // Nothing enabled: no set and no new folder; the two most recently used sets stay.
  setEnabled(userData, []);
  res = run(userData);
  common(res, 0, p);
  const none = setFolders(userData);
  const expectedNone = [hashes[0], hashes[3]].sort();
  if (JSON.stringify(none) !== JSON.stringify(expectedNone)) p.push(`nothing enabled: ${none}, expected ${expectedNone}`);
  return [p, res];
});

let failed = 0;
for (const c of CASES) {
  let problems, res;
  try {
    [problems, res] = c.fn();
  } catch (error) {
    problems = [`threw ${error.stack ?? error}`];
  }
  const seconds = res ? `${res.seconds.toFixed(1)} s` : '-';
  console.log(`${problems.length ? 'FAIL' : 'pass'}  ${c.name}  (exit ${res?.r.status}, ${seconds})${problems.length ? `: ${problems.join('; ')}` : ''}`);
  if (problems.length) {
    failed++;
    if (res) console.log(res.output.split(/\r?\n/).filter((l) => l.startsWith('[mods]') || l.startsWith('mods-check')).slice(0, 16).map((l) => `      | ${l}`).join('\n'));
  }
}
if (failed) console.log(`mods-check: temp roots kept in ${BASE}`);
else fs.rmSync(BASE, { recursive: true, force: true });
console.log(`mods-check: ${CASES.length - failed}/${CASES.length} pass`);
process.exit(failed ? 1 : 0);
