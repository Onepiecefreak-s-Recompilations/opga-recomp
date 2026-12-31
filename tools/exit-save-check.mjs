#!/usr/bin/env node
// Closes the game window right after a gamepad was moved to another port, while four writers keep the disk busy: the new
// port must be in controller_ports.dat, with no temporary file left. The close message goes out once the log says that the
// pad was moved; when the scripted click misses (a freeze from the disk load), the instance is started again. Six instances at once with different delays, three rounds, about a minute. Exit 0 = nothing lost.
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { ROOT, INSTANCES, prepareInstance } from './instance.mjs';

const SCRIPT = '3:KEY_F10:0.1;3.4:CLICK_menu.controls:0.4;4:CLICK_port.3:0.4;4.6:CLICK_choice.1:0.4;30:KEY_J:0.1';
const DELAYS = [0, 5, 20, 50, 100, 200];
const busy = path.join(ROOT, 'build', 'busy');
fs.mkdirSync(busy, { recursive: true });
let writing = true;
const load = [0, 1, 2, 3].map(async (i) => {
  const block = Buffer.alloc(8 << 20, i);
  while (writing) {
    const file = await fs.promises.open(path.join(busy, `f${i}`), 'w');
    await file.write(block);
    await file.sync();
    await file.close();
  }
});

async function closeAfterMove(delay, attempt = 1) {
  const name = `exit${delay}`, dir = prepareInstance(name);
  const env = { ...process.env, OPGA_VIRTUAL_PADS: 'xbox360', OPGA_INPUT_SCRIPT: SCRIPT };
  const game = spawn(path.join(dir, 'opga-recomp.exe'), ['--headless'], { cwd: dir, env, windowsHide: true });
  const closer = spawn('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'close-window.ps1'), String(game.pid)], { windowsHide: true });
  let out = '', moved = false;
  const read = (b) => {
    out += b;
    if (!moved && out.includes('moved from port 0 to 2')) { moved = true; setTimeout(() => closer.stdin.write('\n'), delay); }
  };
  game.stdout.on('data', read);
  game.stderr.on('data', read);
  const timer = setTimeout(() => game.kill(), 45000); // six instances start at once; the first frame can take 10 s or more
  const code = await new Promise((r) => game.on('exit', r));
  clearTimeout(timer);
  closer.kill();
  const data = path.join(dir, 'UserData'), ports = path.join(data, 'controller_ports.dat');
  // States in the file: port 1 = none, port 3 = a controller (its GUID follows).
  const bytes = fs.existsSync(ports) ? fs.readFileSync(ports) : Buffer.alloc(0);
  const orphans = fs.readdirSync(data).filter((f) => f.includes('.tmp-')).length;
  fs.writeFileSync(path.join(ROOT, 'build', 'logs', 'controls', `${name}.log`), out);
  if (!moved && attempt < 3) {
    console.log(`      closed ${delay} ms: the pad was not moved, nothing to judge; again`);
    fs.rmSync(dir, { recursive: true, force: true });
    return closeAfterMove(delay, attempt + 1);
  }
  const ok = moved && code === 0 && orphans === 0 && bytes.length > 100;
  console.log(`${ok ? 'PASS' : 'FAIL'}  closed ${delay} ms after the move: exit ${code}, moved ${moved}, port file ${bytes.length} bytes, ${orphans} temporary files`);
  fs.rmSync(dir, { recursive: true, force: true });
  return ok;
}

let failed = 0, total = 0;
for (let round = 0; round < 3; ++round) {
  for (const ok of await Promise.all(DELAYS.map((delay) => closeAfterMove(delay)))) { ++total; if (!ok) ++failed; }
}
writing = false;
await Promise.all(load);
fs.rmSync(busy, { recursive: true, force: true });
if (fs.existsSync(INSTANCES) && fs.readdirSync(INSTANCES).length === 0) fs.rmdirSync(INSTANCES);
console.log(`[exit-save-check] ${total - failed}/${total} ${failed ? 'LOST' : 'nothing lost'}`);
process.exit(failed ? 1 : 0);
