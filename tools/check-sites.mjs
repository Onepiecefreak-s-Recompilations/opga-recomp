#!/usr/bin/env node
// Checks projects/<project>/sites.toml, the hook-site manifest of the mod system (docs/mod-system-design.md 9.1).
// The binding check of the gates (docs/mod-system-phase0.md step 4; tools/m1-gate.mjs runs it).
//
//   node tools/check-sites.mjs [--project opga] [--list] [--ghidra] [--json]
//
// The checks run in the translator (`translator check-sites`, translator/src/Translator.Core/Sites/SitesChecker.cs).
// Every row must sit on a MAP.txt function start whose name it carries (sdk.<name> / game.<name>); a row with mkw must
// match the MKWii symbol of that address by name (projects/mkwii-reference/MAP.txt) or by a rebind_overrides.tsv line;
// a platform row must equal the OPGA_PLATFORM line on its address in runtime/src (provider, source, base, the effects
// of the provider's definition; one per address), a wrap row must be provider = "hub" and bound by the Hook Hub in its
// source; no kind = "thunk" rows, no effects = "eabi" yet, wrap rows keep effects = "full", thread = "interrupt" only
// on platform rows, the cited vault page exists. The [thunks] table (the callback thunk pool, docs/mod-system-phase3.md
// F2) needs no MAP.txt start: it must equal runtime/include/mods/thunks.h kPoolBase / kPoolCount, lie inside mod RAM
// (mods/mod_ram.h kBase, kSize) and stay above the runtime arena (below kThunkPoolBase), and no row may sit in it.
//
// --ghidra (opt-in): also asks the running Ghidra of project opga (GhidraMCP over HTTP, ports 8089-8104) that a
// function starts at every row's address and, where Ghidra has a prototype and the row a typed signature, that the
// parameter counts agree. Ghidra's default prototype ("undefined f(void)") is not compared.
//
// Prints the bad rows (every row with --list), then one JSON summary line {sites, ok, bad, platform, wrap, thunk,
// base, thunks (the pool size)}. Exit 0 = all ok, 1 = bad rows, 2 = error. Builds the Release translator when it is
// missing or older than its sources.
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const argv = process.argv.slice(2);
const opt = (k) => { const i = argv.indexOf(k); return i >= 0 ? argv[i + 1] : undefined; };
const project = opt('--project') ?? process.env.OPGA_PROJECT ?? 'opga';
const CLI = path.join(ROOT, 'translator/src/Translator.Cli');
const DLL = path.join(CLI, 'bin/Release/net11.0/Translator.Cli.dll');

function newestSource(dir) {
  let newest = 0;
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    if (e.name === 'bin' || e.name === 'obj') continue;
    const p = path.join(dir, e.name);
    if (e.isDirectory()) newest = Math.max(newest, newestSource(p));
    else if (/\.(cs|csproj|props|targets)$/.test(e.name)) newest = Math.max(newest, fs.statSync(p).mtimeMs);
  }
  return newest;
}

function translator() {
  const stale = !fs.existsSync(DLL) || newestSource(path.join(ROOT, 'translator/src')) > fs.statSync(DLL).mtimeMs;
  if (stale) {
    execFileSync('dotnet', ['build', path.join(CLI, 'Translator.Cli.csproj'), '-c', 'Release', '-nologo', '-v', 'q'],
      { cwd: ROOT, stdio: ['ignore', 'ignore', 'inherit'] });
  }
  return DLL;
}

function checkSites() {
  const args = [translator(), 'check-sites', '--project', path.join(ROOT, 'projects', project, 'recomp.yml'), '--json'];
  let out;
  try {
    out = execFileSync('dotnet', args, { cwd: ROOT, encoding: 'utf8', maxBuffer: 64 << 20, stdio: ['ignore', 'pipe', 'inherit'] });
  } catch (e) {
    // Exit 1 = bad rows: the JSON is still on stdout.
    if (e.status !== 1 || !e.stdout) throw new Error(`translator check-sites failed (exit ${e.status})`);
    out = e.stdout;
  }
  return JSON.parse(out.trim().split(/\r?\n/).pop());
}

function get(port, route, timeout = 5000) {
  return new Promise((resolve, reject) => {
    const req = http.get({ host: '127.0.0.1', port, path: route, timeout }, (res) => {
      let body = '';
      res.setEncoding('utf8');
      res.on('data', (c) => { body += c; });
      res.on('end', () => resolve({ status: res.statusCode, body }));
    });
    req.on('timeout', () => req.destroy(new Error('timeout')));
    req.on('error', reject);
  });
}

async function ghidraPort() {
  for (let port = 8089; port <= 8104; port++) {
    try {
      const { body } = await get(port, '/mcp/instance_info', 1000);
      if (JSON.parse(body).project === 'opga') return port;
    } catch { /* not this port */ }
  }
  return null;
}

const paramCount = (params) => {
  const p = params.trim();
  if (p === '' || p === 'void') return 0;
  let depth = 0; let n = 1;
  for (const c of p) { if ('(<['.includes(c)) depth++; else if (')>]'.includes(c)) depth--; else if (c === ',' && depth === 0) n++; }
  return n;
};

async function checkGhidra(rows) {
  const port = await ghidraPort();
  if (port === null) throw new Error('--ghidra: no Ghidra instance with project opga on ports 8089-8104 (.claude/ghidra-mcp/project.md "Starting Ghidra")');
  const stats = { port, checked: 0, compared: 0, noPrototype: 0, raw: 0 };
  for (const row of rows) {
    const { status, body } = await get(port, `/get_function_by_address?address=0x${row.address}&program=main.dol`, 15000);
    stats.checked++;
    const entry = body.match(/^Entry:\s*([0-9A-Fa-f]+)/m);
    const sig = body.match(/^Signature:\s*(.*?)\s+[^\s(]+\((.*)\)\s*$/m);
    if (status !== 200 || !entry || entry[1].toUpperCase().padStart(8, '0') !== row.address) {
      row.ok = false;
      row.problems.push(`Ghidra has no function starting at ${row.address}`);
      continue;
    }
    if (row.signature === 'raw') { stats.raw++; continue; }
    if (!sig || (/^undefined\d*$/.test(sig[1]) && sig[2].trim() === 'void')) { stats.noPrototype++; continue; }
    const mine = row.signature.match(/^[^(]*\((.*)\)$/);
    stats.compared++;
    if (mine && paramCount(mine[1]) !== paramCount(sig[2])) {
      row.ok = false;
      row.problems.push(`signature "${row.signature}" has ${paramCount(mine[1])} parameters, Ghidra's "${sig[1]} (${sig[2]})" has ${paramCount(sig[2])}`);
    }
  }
  return stats;
}

try {
  const result = checkSites();
  let ghidra;
  if (argv.includes('--ghidra')) ghidra = await checkGhidra(result.rows);
  const ok = result.rows.filter((r) => r.ok).length;
  const summary = { ...result.summary, ok, bad: result.rows.length - ok + result.problems.length, ...(ghidra ? { ghidra } : {}) };
  if (argv.includes('--json')) {
    console.log(JSON.stringify({ ...result, summary }, null, 1));
  } else {
    for (const r of result.rows) {
      if (!r.ok || argv.includes('--list')) {
        console.log(`${r.ok ? 'ok ' : 'BAD'} ${r.address} ${r.kind.padEnd(8)} ${r.name} ${r.provider} ${r.source} :: ${r.ok ? r.evidence : r.problems.join('; ')}`);
      }
    }
    for (const p of result.problems) console.log(`BAD ${p}`);
  }
  console.log(JSON.stringify(summary));
  process.exit(summary.bad ? 1 : 0);
} catch (e) {
  console.error(`check-sites: ${e.message || e}`);
  console.log(JSON.stringify({ sites: 0, ok: 0, bad: -1, error: String(e.message || e).split('\n')[0] }));
  process.exit(2);
}
