#!/usr/bin/env node
// M1 gate: is the rebind finished?
//
// M1 ("runtime SDK bindings re-pointed at GOQEAF, check-bindings clean") is finished when no runtime source still
// carries an OPGA_TODO address (fatal when reached) or an OPGA_UNBOUND registration (an MKWii HLE that binds to
// nothing), and every hook site passes tools/check-sites.mjs (projects/opga/sites.toml; it replaced
// tools/check-bindings.mjs in mod system phase 0, step 4). Each site is resolved either with GOQEAF's address
// (projects/opga/sdk_names.tsv or rebind_overrides.tsv, citing the game's instruction) or by removing the code that
// GOQEAF does not have (Wii-only layers, functions the game lacks, HLEs the translated code replaces).
//
// Usage: node tools/m1-gate.mjs [--json]   (exit 0 = M1 finished, 1 = sites left, 2 = error)
// Used as the gate of the M1 point in the open-points loop (.claude/hooks/opga-loop.mjs add --gate).

import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const SCAN = ['runtime/src', 'runtime/include'];
const SITE_RX = /OPGA_(TODO|UNBOUND)\(\s*([A-Z][A-Z0-9_]*)\s*,\s*(?:0x)?([0-9A-Fa-f]{8})/g;

function walk(dir, out) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) walk(p, out);
    else if (/\.(c|cc|cpp|cxx|h|hpp|inc)$/i.test(e.name)) out.push(p);
  }
  return out;
}

function scan() {
  const sites = [];
  for (const rel of SCAN) {
    for (const file of walk(path.join(ROOT, rel), [])) {
      const lines = fs.readFileSync(file, 'utf8').split(/\r?\n/);
      lines.forEach((line, i) => {
        if (/^\s*#\s*define\b/.test(line)) return;
        for (const m of line.matchAll(SITE_RX)) {
          sites.push({ kind: m[1], macro: m[2], mkw: m[3].toUpperCase(), file: path.relative(ROOT, file).replace(/\\/g, '/'), line: i + 1 });
        }
      });
    }
  }
  return sites;
}

function bindings() {
  try {
    const out = execFileSync(process.execPath, [path.join(ROOT, 'tools', 'check-sites.mjs')], { cwd: ROOT, encoding: 'utf8' });
    return JSON.parse(out.trim().split(/\r?\n/).pop());
  } catch (e) {
    const text = `${e.stdout || ''}`.trim().split(/\r?\n/).pop() || '';
    try {
      return JSON.parse(text);
    } catch {
      return { sites: 0, ok: 0, bad: -1, error: String(e.message || e).split('\n')[0] };
    }
  }
}

try {
  const sites = scan();
  const b = bindings();
  const todo = sites.filter((s) => s.kind === 'TODO');
  const unbound = sites.filter((s) => s.kind === 'UNBOUND');
  const byFile = new Map();
  for (const s of sites) {
    const e = byFile.get(s.file) || { todo: 0, unbound: 0 };
    e[s.kind === 'TODO' ? 'todo' : 'unbound'] += 1;
    byFile.set(s.file, e);
  }
  const files = [...byFile.entries()].sort((a, b2) => b2[1].todo + b2[1].unbound - (a[1].todo + a[1].unbound));
  const finished = todo.length === 0 && unbound.length === 0 && b.bad === 0;

  if (process.argv.includes('--json')) {
    console.log(JSON.stringify({ finished, todo: todo.length, unbound: unbound.length, bindings: b, files: Object.fromEntries(files), sites }, null, 1));
  } else {
    console.log(`M1 gate: ${finished ? 'FINISHED' : 'not finished'} — OPGA_TODO ${todo.length} (${new Set(todo.map((s) => s.mkw)).size} distinct), OPGA_UNBOUND ${unbound.length}, check-sites ${b.ok}/${b.sites} ok, ${b.bad} bad${b.error ? ` (${b.error})` : ''}`);
    for (const [file, e] of files.slice(0, 12)) console.log(`  ${String(e.todo + e.unbound).padStart(3)}  ${file} (todo ${e.todo}, unbound ${e.unbound})`);
    if (files.length > 12) console.log(`  ... ${files.length - 12} more files`);
  }
  process.exit(finished ? 0 : 1);
} catch (e) {
  console.error(`M1 gate error: ${e.message || e}`);
  process.exit(2);
}
