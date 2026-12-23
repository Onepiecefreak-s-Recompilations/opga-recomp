#!/usr/bin/env node
// M3 gate: are the Wii-only runtime layers gone?
//
// M3 ("Wii-only runtime layers replaced") is finished when the runtime (runtime/src, runtime/include, runtime/tests,
// runtime/cmake, runtime/CMakeLists.txt) and tools/run.ps1 carry no Wii-only module and no Wii-only identifier in code:
// no IOS / IPC (ioctl / IoVector), NAND / ISFS, SC / SYSCONF, ES, WC24 / KD, Bluetooth, Wii Remote / WPAD / KPAD, Riivolution,
// Hollywood (GPIO, 0xCD00xxxx registers), MEM2, Broadway, RVL, Wii AX (AXPBWii / AXWii) or Wii disc layout, in any case. Comments may still name the
// Wii (as a contrast or history); code may not. A hit that is legitimate on the GameCube is listed with its reason in
// tools/m3_allowlist.tsv ("path<TAB>regex<TAB>reason"); the gate prints the allowlist size so it stays small and visible.
// The Wii disc magic 0x5D1C9EA3 is also forbidden (GameCube discs carry 0xC2339F3D at +0x1C).
//
// Usage: node tools/m3-gate.mjs [--json]   (exit 0 = M3 finished, 1 = hits left, 2 = error)
// Used as the gate of the M3 point in the open-points loop (.claude/hooks/opga-loop.mjs add --gate).

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const SCAN = ['runtime/src', 'runtime/include', 'runtime/tests', 'runtime/game', 'runtime/cmake', 'runtime/CMakeLists.txt', 'tools/run.ps1'];
const EXT = /\.(c|cc|cpp|cxx|h|hpp|inc|mm|s|cmake|txt|ps1)$/i;

// Files whose very existence is a Wii layer.
const FILE_RX = /(^|\/)(bluetooth|wiimote|wc24)(\/|_)|(^|\/)(nand_|riivolution|hollywood_gpio|sc_serial|console_identity|bt_|kd_offline)[^/]*$/i;

// Wii-only identifiers (matched as substrings of identifiers, in code only).
const TOKEN_RX = new RegExp(
  [
    'NAND', 'Nand', 'nand', 'ISFS', 'Isfs', 'isfs', '\\bIOS\\b', 'IOS_', '\\bIos[A-Z_]', '\\bios_', '\\bIpc[A-Z]', 'IPC_', '\\bipc[A-Z_]',
    'IoVector', 'ioctl', 'Ioctl', 'IOCTL',
    'Wiimote', 'wiimote', 'WIIMOTE', 'WPAD', 'Wpad', 'wpad', 'KPAD', 'Kpad', '(?<!trac)kpad', 'Bluetooth', 'bluetooth', 'BLUETOOTH',
    '\\bBT_', '\\bbt_', 'WC24', 'wc24', '\\bKD_', 'kd_offline',
    'SYSCONF', 'Sysconf', 'sysconf', '\\bSC[A-Z][a-z]', 'Riivolution', 'riivolution', 'RIIVOLUTION', 'Hollywood', 'hollywood',
    'HOLLYWOOD', 'Gpio', 'GPIO', 'gpio', 'MEM2', 'Mem2', 'mem2', 'Broadway', 'BROADWAY', 'AXPBWii', 'AXWii', 'Wii', 'WII',
    '\\bwii', '_wii', 'RVL', 'Rvl', '\\brvl', 'revolution', 'Revolution', '\\bDWC', '\\bHBM', 'ESP_', '\\bES_',
    '5D1C9EA3', '5d1c9ea3', '0x[Cc][Dd][08][0-9A-Fa-f]{5}\\b', '0x0[Dd]8[0-9A-Fa-f]{5}\\b',
  ].join('|'),
  'g',
);

function stripComments(text, file) {
  if (/\.ps1$/i.test(file)) return text.replace(/<#[\s\S]*?#>/g, (m) => m.replace(/[^\n]/g, ' ')).replace(/(^|\s)#.*$/gm, '$1');
  if (/\.(cmake|txt)$/i.test(file)) return text.replace(/(^|\s)#.*$/gm, '$1');
  // C / C++: drop // and /* */ comments but keep string and character literals (a "//" inside a string is code).
  let out = '';
  for (let i = 0; i < text.length; ) {
    const c = text[i];
    const n = text[i + 1];
    if (c === '"' || c === "'") {
      let j = i + 1;
      while (j < text.length && text[j] !== c && text[j] !== '\n') j += text[j] === '\\' ? 2 : 1;
      out += text.slice(i, j + 1);
      i = j + 1;
    } else if (c === '/' && n === '/') {
      while (i < text.length && text[i] !== '\n') i++;
    } else if (c === '/' && n === '*') {
      const end = text.indexOf('*/', i + 2);
      const stop = end < 0 ? text.length : end + 2;
      out += text.slice(i, stop).replace(/[^\n]/g, ' ');
      i = stop;
    } else {
      out += c;
      i++;
    }
  }
  return out;
}

function walk(p, out) {
  if (!fs.existsSync(p)) return out;
  const st = fs.statSync(p);
  if (st.isDirectory()) {
    for (const e of fs.readdirSync(p)) walk(path.join(p, e), out);
  } else if (EXT.test(p)) out.push(p);
  return out;
}

function loadAllowlist() {
  const f = path.join(ROOT, 'tools', 'm3_allowlist.tsv');
  if (!fs.existsSync(f)) return [];
  return fs.readFileSync(f, 'utf8').split(/\r?\n/).filter((l) => l.trim() && !l.startsWith('#')).map((l) => {
    const [file, rx, reason] = l.split('\t');
    if (!file || !rx || !reason) throw new Error(`m3_allowlist.tsv: bad row: ${l}`);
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
    if (FILE_RX.test(rel)) fileHits.push(rel);
    const lines = stripComments(fs.readFileSync(abs, 'utf8'), rel).split(/\r?\n/);
    lines.forEach((line, i) => {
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
    console.log(JSON.stringify({ finished, wiiFiles: fileHits, hits, allowlist: allow.length }, null, 1));
  } else {
    console.log(`M3 gate: ${finished ? 'FINISHED' : 'not finished'} — Wii-only files ${fileHits.length}, Wii identifiers in code ${hits.length} (${byFile.size} files), allowlist ${allow.length}`);
    for (const f of fileHits.slice(0, 8)) console.log(`  file  ${f}`);
    if (fileHits.length > 8) console.log(`  ... ${fileHits.length - 8} more Wii-only files`);
    const top = [...byFile.entries()].sort((a, b) => b[1] - a[1]);
    for (const [f, n] of top.slice(0, 10)) console.log(`  ${String(n).padStart(3)}  ${f}`);
    if (top.length > 10) console.log(`  ... ${top.length - 10} more files`);
  }
  process.exit(finished ? 0 : 1);
} catch (e) {
  console.error(`M3 gate error: ${e.message || e}`);
  process.exit(2);
}
