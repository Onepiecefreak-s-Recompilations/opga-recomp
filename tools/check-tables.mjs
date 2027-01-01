#!/usr/bin/env node
// Checks projects/<project>/tables.toml, the relocation map of the mod system (docs/mod-system-design.md 8.3,
// docs/mod-system-phase4.md step 1), against the code of main.dol.
//
//   node tools/check-tables.mjs [--project opga] [--list] [--table-audit] [--json]
//
// The checks run in the translator (`translator check-tables`, translator/src/Translator.Core/Tables/TablesChecker.cs),
// on the translator's own view of the code: each MAP.txt function is lifted by the translator's front end, put into SSA
// and folded like the emitter folds constants (BuildKnownUIntConstants), with r13 / r2 = the SDA bases of recomp.yml and
// no value carried across a call. Every row must pass:
//   - every at / site / anchor / end site / reader is an instruction inside a MAP.txt function, every [[unmapped]]
//     entry a function start;
//   - [[table]]: each site folds to a value or effective address inside the table, each anchor inside it, each end site
//     to its end, each data ref holds an address inside it; a site listed by two relocated tables is refused;
//   - [[bound]] / [[limit]]: the instruction holds the vanilla immediate (cmpwi / cmplwi / li / addi / mtctr of a li);
//     a limit with `word` is a register compare and the data word holds the vanilla value;
//   - [[quirk]], proved before any rewrite (G9): eq = the compare holds vanilla_id and its CR field feeds only beq / bne;
//     tree / split / range = the compare-and-branch span run for ids 0-0xFF sends exactly vanilla_id (or the ranges)
//     away from the default exit; arith = the straight line after the subfic computes id == vanilla_id (or !=);
//     mask = an slw of 1 ANDed with mask, mask = the bits of vanilla_id; encoding = the compare holds vanilla_id;
//   - the matching rule: every folded value or effective address inside a table at an instruction the table does not
//     list fails ("unlisted"), unless it steps from a register that already points into the table; a value equal to a
//     table's end is a warning ("end_constants").
// Hex literals in runtime/src and runtime/include inside a table are listed (runtime_literals). Since phase 4 step 2 a
// literal in a relocated table must be read through mods::tables::Resolve / Address on its line (the game reads the
// copy) or be marked "tables: vanilla"; an open one fails.
// The tables region (phase 4 step 2, G4): the layout of the relocated tables' copies from 0x81800000 must match
// runtime/include/mods/mod_ram.h (kTablesBase = kBase, the region below kThunkPoolBase); summary "region".
//
// Phase 4 step 4: every bound and quirk row is also planned as the translation rewrites it (TablesWords.cs,
// TablesRewrites.cs: bound words, end words, flag / split / mask tables, the tree exits and their dead CR fields); a
// refusal is a problem ("rewrite: ..."), each row's evidence says "rewritten: ..." or "kept: <reason>", and the summary
// has "rewrites" {bound_words, kept_bounds, end_words, quirks, kept_quirks, instructions, flag_tables, split_tables,
// mask_tables, words}.
// --table-audit prints the unlisted constants and end constants as rows ready for tables.toml.
// Prints the bad rows (every row with --list), then one JSON summary line {tables, relocated, in_place, bounds, quirks,
// unmapped, limits, record_fields, sites, anchors, end_sites, ok, bad, unlisted, end_constants, warnings,
// runtime_literals, runtime_literals_vanilla, runtime_literals_moved, runtime_literals_open, functions, unliftable,
// region}. Exit 0 = all ok, 1 = bad rows, 2 = error. Builds the Release translator when
// it is missing or older than its sources.
import fs from 'node:fs';
import path from 'node:path';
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

function checkTables() {
  const args = [translator(), 'check-tables', '--project', path.join(ROOT, 'projects', project, 'recomp.yml'), '--json'];
  let out;
  try {
    out = execFileSync('dotnet', args, { cwd: ROOT, encoding: 'utf8', maxBuffer: 256 << 20, stdio: ['ignore', 'pipe', 'inherit'] });
  } catch (e) {
    // Exit 1 = bad rows: the JSON is still on stdout.
    if (e.status !== 1 || !e.stdout) throw new Error(`translator check-tables failed (exit ${e.status})`);
    out = e.stdout;
  }
  return JSON.parse(out.trim().split(/\r?\n/).pop());
}

try {
  const result = checkTables();
  if (argv.includes('--json')) {
    console.log(JSON.stringify(result, null, 1));
  } else {
    for (const r of result.rows) {
      if (!r.ok || argv.includes('--list')) {
        const warn = r.warnings.length ? ` [warn: ${r.warnings.join('; ')}]` : '';
        console.log(`${r.ok ? 'ok ' : 'BAD'} ${r.kind.padEnd(12)} ${r.id} :: ${r.ok ? r.evidence : r.problems.join('; ')}${warn}`);
      }
    }
    for (const u of result.unlisted) {
      console.log(`BAD unlisted     ${u.address} ${u.kind.padEnd(5)} 0x${u.value} in ${u.tables.join(' / ')} :: ${u.function}: ${u.disassembly}`);
    }
    for (const p of result.problems) console.log(`BAD ${p}`);
    if (argv.includes('--list') || argv.includes('--table-audit')) {
      for (const e of result.end_constants) console.log(`warn end constant ${e.address} 0x${e.value} = end of ${e.table} :: ${e.function}: ${e.disassembly}`);
      for (const l of result.runtime_literals) console.log(`note runtime literal ${l.file}:${l.line} 0x${l.value} in ${l.table}${l.vanilla ? ' (tables: vanilla)' : ''}${l.moved ? ' (read through mods::tables)' : ''}`);
    }
    const r = result.summary.region;
    if (r) console.log(`${r.ok ? 'ok ' : 'BAD'} region       0x${r.base}-0x${r.end} (+0x${r.size}, ${r.copies} copies) against mods/mod_ram.h`);
    if (argv.includes('--table-audit')) {
      const byTable = new Map();
      for (const u of result.unlisted) {
        const name = u.tables[0].split(' ')[0];
        if (!byTable.has(name)) byTable.set(name, []);
        byTable.get(name).push(u);
      }
      for (const [name, rows] of [...byTable].sort(([a], [b]) => a.localeCompare(b))) {
        console.log(`# ${name}: sites or anchors`);
        for (const u of rows) console.log(`  0x${u.address},   # ${u.function}: ${u.disassembly} = 0x${u.value} (${u.tables[0]}${u.kind === 'ea' ? ', effective address' : ''})`);
      }
    }
  }
  console.log(JSON.stringify(result.summary));
  process.exit(result.summary.bad ? 1 : 0);
} catch (e) {
  console.error(`check-tables: ${e.message || e}`);
  console.log(JSON.stringify({ tables: 0, ok: 0, bad: -1, error: String(e.message || e).split('\n')[0] }));
  process.exit(2);
}
