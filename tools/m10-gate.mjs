#!/usr/bin/env node
// M10 gate: is the launcher a GameCube launcher?
//
// M10 ("Launcher: GameCube disc check and extraction (no partitions), memory card instead of NAND / SYSCONF") is
// finished when nothing under launcher/ (C#, scripts, project files, docs; comments and user-facing text included)
// still assumes a Wii disc or a Wii console: no NAND / SYSCONF seeding, no partitions / tickets / TMD / title keys /
// WBFS, no Wii / RVL / Wii Remote / Bluetooth wording, no leftovers of the template games (Mario Kart Wii, Unlimited
// Adventure / Cruise) and no files the GOQEAF disc does not have (files/memcard/banner.tpl: the GameCube banner is
// opening.bnr). A legitimate hit (e.g. the credit for an upstream project by its real name) is listed in
// tools/m10_allowlist.tsv ("path<TAB>regex<TAB>reason"). The build-wide CMake prefix MKW_ (MKW_NP_*, MKW_TEST_*) is not a launcher
// assumption and is not matched.
//
// Usage: node tools/m10-gate.mjs [--json]   (exit 0 = M10 finished, 1 = hits left, 2 = error)
// Used as the gate of the M10 point in the open-points loop (.claude/hooks/opga-loop.mjs add --gate).

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const SCAN = ['launcher'];
// artifacts/ and dist/ are downloads and build output (git-ignored), not launcher sources.
const SKIP_DIR = /(^|\/)(bin|obj|node_modules|\.vs|artifacts|dist)(\/|$)/;
const EXT = /\.(cs|csproj|props|targets|ps1|psm1|sh|command|md|txt|json|yml|yaml|cmake|plist|xml|resx|manifest|iss|nsi)$/i;
const FORBIDDEN_FILES = [/SysconfSeed\.cs$/i, /Nand[A-Za-z]*\.cs$/i];

const TOKEN_RX = new RegExp(
  [
    '\\bnand\\b', 'Nand[A-Z]', 'NAND', 'sysconf', 'SYSCONF', 'Sysconf', 'shared2', 'setting\\.txt',
    '\\bWii\\b', '\\bwii\\b', 'Wii[A-Z]', '\\bWII\\b', '\\bRVL\\b', '\\brvl\\b', 'Wii ?Remote', 'Wiimote', 'wiimote',
    '[Bb]luetooth', '[Pp]artition', '[Tt]icket', '\\bTMD\\b', '\\btmd\\b', '[Tt]itle ?[Kk]ey', '[Cc]ommon ?[Kk]ey',
    '\\bWBFS\\b', '\\bwbfs\\b', 'Mario ?Kart', '\\bMKW(?!_)', 'mkwii', '\\bRMC[EPJK]', 'Unlimited ?(Adventure|Cruise)',
    '\\bOPUA\\b', '\\bopua\\b', '\\bOPUC\\d?\\b', '\\bopuc\\d?\\b', 'banner\\.tpl', 'memcard/', 'memcard\\\\\\\\',
    '"memcard"', 'System Memory', '\\bIOS\\b', '\\bMEM2\\b', 'Nunchuk', 'Classic Controller', '\\bmkw(?!_)',
  ].join('|'),
  'g',
);

function walk(p, out) {
  if (!fs.existsSync(p)) return out;
  const rel = path.relative(ROOT, p).replace(/\\/g, '/');
  if (SKIP_DIR.test(rel)) return out;
  const st = fs.statSync(p);
  if (st.isDirectory()) for (const e of fs.readdirSync(p)) walk(path.join(p, e), out);
  else if (EXT.test(p)) out.push(p);
  return out;
}

function loadAllowlist() {
  const f = path.join(ROOT, 'tools', 'm10_allowlist.tsv');
  if (!fs.existsSync(f)) return [];
  return fs.readFileSync(f, 'utf8').split(/\r?\n/).filter((l) => l.trim() && !l.startsWith('#')).map((l) => {
    const [file, rx, reason] = l.split('\t');
    if (!file || !rx || !reason) throw new Error(`m10_allowlist.tsv: bad row: ${l}`);
    return { file, rx: new RegExp(rx), reason };
  });
}

try {
  const allow = loadAllowlist();
  const files = SCAN.flatMap((r) => walk(path.join(ROOT, r), []));
  const fileHits = [];
  const hits = [];
  for (const abs of files) {
    const rel = path.relative(ROOT, abs).replace(/\\/g, '/');
    if (FORBIDDEN_FILES.some((rx) => rx.test(rel))) fileHits.push(rel);
    fs.readFileSync(abs, 'utf8').split(/\r?\n/).forEach((line, i) => {
      for (const m of line.matchAll(TOKEN_RX)) {
        if (allow.some((a) => a.file === rel && a.rx.test(line))) continue;
        hits.push({ file: rel, line: i + 1, token: m[0], text: line.trim().slice(0, 160) });
      }
    });
  }
  const byFile = new Map();
  for (const h of hits) byFile.set(h.file, (byFile.get(h.file) || 0) + 1);
  const finished = fileHits.length === 0 && hits.length === 0;
  if (process.argv.includes('--json')) {
    console.log(JSON.stringify({ finished, forbiddenFiles: fileHits, hits, allowlist: allow.length }, null, 1));
  } else {
    console.log(`M10 gate: ${finished ? 'FINISHED' : 'not finished'} — Wii-era files ${fileHits.length}, Wii-era references ${hits.length} (${byFile.size} files), allowlist ${allow.length}`);
    for (const f of fileHits) console.log(`  file  ${f}`);
    const top = [...byFile.entries()].sort((a, b) => b[1] - a[1]);
    for (const [f, n] of top.slice(0, 12)) console.log(`  ${String(n).padStart(3)}  ${f}`);
    if (top.length > 12) console.log(`  ... ${top.length - 12} more files`);
  }
  process.exit(finished ? 0 : 1);
} catch (e) {
  console.error(`M10 gate error: ${e.message || e}`);
  process.exit(2);
}
