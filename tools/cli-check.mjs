#!/usr/bin/env node
// Command-line refusal check (runtime/src/main.cpp): the game runtime accepts only --headless and --disable-mod <id>.
// Every other option, and --disable-mod without an id, must end the process at once with its message on stderr and
// exit code 1: no crash, no popup, no crash artifacts (the run's UserData/Logs/run_* folder holds only the process
// transcript console.log, and that has no crash report).
//
//   node tools/cli-check.mjs [exe]      (default build/native/opga-recomp.exe)
//
// Each case gets 20 s; a process still running then (a modal popup, a hang) is killed and the case fails.
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const EXE = path.resolve(process.argv[2] ?? path.join(ROOT, 'build', 'native', 'opga-recomp.exe'));
const LOGS = path.join(path.dirname(EXE), 'UserData', 'Logs');

const CASES = [
  { args: ['--bogus'], expect: /Unknown command-line option '--bogus'/ },
  { args: ['--headless', '--frobnicate=1'], expect: /Unknown command-line option '--frobnicate=1'/ },
  { args: ['--disable-mod'], expect: /--disable-mod needs the id of a bundled mod/ },
];
const FORBID = [/Structured exception/, /crash artifacts written/, /DUMPING CPU STATE/, /terminate called/];

const runs = () => (fs.existsSync(LOGS) ? fs.readdirSync(LOGS).filter((n) => n.startsWith('run_')).sort() : []);

let failed = 0;
for (const c of CASES) {
  const before = new Set(runs());
  const started = Date.now();
  const r = spawnSync(EXE, c.args, { cwd: path.dirname(EXE), encoding: 'utf8', timeout: 20000, killSignal: 'SIGKILL' });
  const seconds = ((Date.now() - started) / 1000).toFixed(1);
  const output = `${r.stdout ?? ''}${r.stderr ?? ''}`;
  const fresh = runs().filter((n) => !before.has(n));
  const problems = [];
  if (r.error && r.error.code === 'ETIMEDOUT') problems.push('still running after 20 s (killed)');
  else if (r.status !== 1) problems.push(`exit code ${r.status ?? r.signal}, expected 1`);
  if (!c.expect.test(output)) problems.push(`no ${c.expect} on stderr`);
  for (const f of FORBID) if (f.test(output)) problems.push(`output has ${f}`);
  for (const run of fresh) {
    const files = fs.readdirSync(path.join(LOGS, run));
    const extra = files.filter((n) => n !== 'console.log');
    if (extra.length) problems.push(`crash artifacts in ${run}: ${extra.join(', ')}`);
    if (files.includes('console.log')) {
      const transcript = fs.readFileSync(path.join(LOGS, run, 'console.log'), 'utf8');
      for (const f of FORBID) if (f.test(transcript)) problems.push(`${run}/console.log has ${f}`);
    }
  }
  console.log(`${problems.length ? 'FAIL' : 'pass'}  ${c.args.join(' ')}  (exit ${r.status}, ${seconds} s)${problems.length ? `: ${problems.join('; ')}` : ''}`);
  if (problems.length) {
    failed++;
    console.log(output.split(/\r?\n/).slice(0, 12).map((l) => `      | ${l}`).join('\n'));
  }
}
console.log(`cli-check: ${CASES.length - failed}/${CASES.length} pass`);
process.exit(failed ? 1 : 0);
