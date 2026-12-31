#!/usr/bin/env node
// Command-line check (runtime/src/main.cpp): the game runtime accepts only --headless, --mods-check and
// --disable-mod <id>. Every other option, and --disable-mod without an id, must end the process at once with its
// message on stderr and exit code 1: no crash, no popup, no crash artifacts (the run's UserData/Logs/run_* folder holds
// only the process transcript console.log, and that has no crash report). --mods-check boots only the mod system,
// prints the path of Logs/mods-report.md and exits 0 (no user mod enabled), with or without --disable-mod; with an
// unknown option it is refused like any other run. With a user mod whose script fails at load (the scripts-error
// fixture, mod system phase 3 step 4) it exits 1 and says the mod's scripts stopped.
//
//   node tools/cli-check.mjs [exe]      (default build/native/opga-recomp.exe)
//
// The refusal cases run in build/native's portable UserData (they write no more than a run_* log folder); the
// --mods-check cases run on a temporary user data folder (OPGA_TEST_USER_DATA_DIR, runtime_config.h), so the report
// and the cache never land in build/native/UserData. Each case gets 20 s; a process still running then (a modal popup,
// a hang) is killed and the case fails.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const EXE = path.resolve(process.argv[2] ?? path.join(ROOT, 'build', 'native', 'opga-recomp.exe'));
const NATIVE_USER_DATA = path.join(path.dirname(EXE), 'UserData');
const TEMP_USER_DATA = fs.mkdtempSync(path.join(os.tmpdir(), 'opga-cli-check-'));
fs.writeFileSync(path.join(TEMP_USER_DATA, 'Config.toml'), '[mods]\ndisabled = []\n\n[paths]\nmods_root = "mods"\n');
const SCRIPT_USER_DATA = fs.mkdtempSync(path.join(os.tmpdir(), 'opga-cli-check-scripts-'));
fs.cpSync(path.join(ROOT, 'runtime', 'tests', 'mods', 'scripts-error'), path.join(SCRIPT_USER_DATA, 'mods'), { recursive: true });
fs.writeFileSync(path.join(SCRIPT_USER_DATA, 'Config.toml'),
  '[mods]\ndisabled = []\nenabled = ["script-error"]\n\n[paths]\nmods_root = "mods"\n');

const REPORT = /^mods-check: report (.+mods-report\.md)\s*$/m;
const CASES = [
  { args: ['--bogus'], expect: /Unknown command-line option '--bogus'/ },
  { args: ['--headless', '--frobnicate=1'], expect: /Unknown command-line option '--frobnicate=1'/ },
  { args: ['--disable-mod'], expect: /--disable-mod needs the id of a bundled mod/ },
  { args: ['--mods-check'], temp: true, status: 0, expect: REPORT },
  { args: ['--mods-check', '--disable-mod', 'cheats-menu'], temp: true, status: 0, expect: REPORT,
    also: /bundled mods: \d+ on \([^)]*\), 1 off \(cheats-menu\)/ },
  { args: ['--disable-mod=credits-skip', '--mods-check'], temp: true, status: 0, expect: REPORT },
  { args: ['--mods-check', '--bogus'], temp: true, expect: /Unknown command-line option '--bogus'/, noReport: true },
  { args: ['--mods-check', '--disable-mod'], temp: true, expect: /--disable-mod needs the id of a bundled mod/, noReport: true },
  { args: ['--mods-check'], scripts: true, status: 1, expect: REPORT,
    also: /^mods-check: every enabled user mod loaded, but the scripts of 1 mod stopped$/m },
];
const FORBID = [/Structured exception/, /crash artifacts written/, /DUMPING CPU STATE/, /terminate called/];

const runs = (logs) => (fs.existsSync(logs) ? fs.readdirSync(logs).filter((n) => n.startsWith('run_')).sort() : []);

let failed = 0;
for (const c of CASES) {
  const userData = c.scripts ? SCRIPT_USER_DATA : c.temp ? TEMP_USER_DATA : NATIVE_USER_DATA;
  const logs = path.join(userData, 'Logs');
  const report = path.join(logs, 'mods-report.md');
  if (c.temp || c.scripts) fs.rmSync(report, { force: true });
  const before = new Set(runs(logs));
  const started = Date.now();
  const env = c.temp || c.scripts ? { ...process.env, OPGA_TEST_USER_DATA_DIR: userData } : process.env;
  const r = spawnSync(EXE, c.args, { cwd: path.dirname(EXE), encoding: 'utf8', timeout: 20000, killSignal: 'SIGKILL', env });
  const seconds = ((Date.now() - started) / 1000).toFixed(1);
  const output = `${r.stdout ?? ''}${r.stderr ?? ''}`;
  const fresh = runs(logs).filter((n) => !before.has(n));
  const status = c.status ?? 1;
  const problems = [];
  if (r.error && r.error.code === 'ETIMEDOUT') problems.push('still running after 20 s (killed)');
  else if (r.status !== status) problems.push(`exit code ${r.status ?? r.signal}, expected ${status}`);
  if (!c.expect.test(output)) problems.push(`no ${c.expect} in the output`);
  if (c.also && !c.also.test(output)) problems.push(`no ${c.also} in the output`);
  if (c.expect === REPORT) {
    const printed = output.match(REPORT);
    if (printed && path.resolve(printed[1]) !== path.resolve(report)) problems.push(`printed ${printed[1]}, expected ${report}`);
    if (!fs.existsSync(report)) problems.push(`no ${report}`);
  }
  if (c.noReport && fs.existsSync(report)) problems.push('a refused command line wrote the mods report');
  for (const f of FORBID) if (f.test(output)) problems.push(`output has ${f}`);
  for (const run of fresh) {
    const files = fs.readdirSync(path.join(logs, run));
    const extra = files.filter((n) => n !== 'console.log');
    if (extra.length) problems.push(`crash artifacts in ${run}: ${extra.join(', ')}`);
    if (files.includes('console.log')) {
      const transcript = fs.readFileSync(path.join(logs, run, 'console.log'), 'utf8');
      for (const f of FORBID) if (f.test(transcript)) problems.push(`${run}/console.log has ${f}`);
    }
  }
  console.log(`${problems.length ? 'FAIL' : 'pass'}  ${c.args.join(' ')}  (exit ${r.status}, ${seconds} s)${problems.length ? `: ${problems.join('; ')}` : ''}`);
  if (problems.length) {
    failed++;
    console.log(output.split(/\r?\n/).slice(0, 12).map((l) => `      | ${l}`).join('\n'));
  }
}
if (failed) console.log(`cli-check: temp user data kept in ${TEMP_USER_DATA} and ${SCRIPT_USER_DATA}`);
else for (const dir of [TEMP_USER_DATA, SCRIPT_USER_DATA]) fs.rmSync(dir, { recursive: true, force: true });
console.log(`cli-check: ${CASES.length - failed}/${CASES.length} pass`);
process.exit(failed ? 1 : 0);
