// A game instance with a folder of its own (build/controls/<name>), so tests can run several side by side without
// touching the developer's UserData: hard links to the build, its own Config.toml and memory card, and a copy of the
// shader caches, so no test waits for shaders.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const NATIVE = path.join(ROOT, 'build', 'native');
export const INSTANCES = path.join(ROOT, 'build', 'controls');

export function prepareInstance(name, configExtra = '', video = '') {
  const dir = path.join(INSTANCES, name);
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(path.join(dir, 'UserData', 'Cache'), { recursive: true });
  for (const f of fs.readdirSync(NATIVE)) if (f === 'opga-recomp.exe' || f.endsWith('.dll') || f === 'dsp_coef.bin') fs.linkSync(path.join(NATIVE, f), path.join(dir, f));
  fs.cpSync(path.join(NATIVE, 'button_icons'), path.join(dir, 'button_icons'), { recursive: true });
  if (fs.existsSync(path.join(NATIVE, 'pointer'))) fs.cpSync(path.join(NATIVE, 'pointer'), path.join(dir, 'pointer'), { recursive: true });
  const cache = path.join(NATIVE, 'UserData', 'Cache');
  if (fs.existsSync(cache)) for (const f of fs.readdirSync(cache)) if (/\.db/.test(f)) fs.copyFileSync(path.join(cache, f), path.join(dir, 'UserData', 'Cache', f));
  fs.writeFileSync(path.join(dir, 'portable.txt'), 'test instance (tools/instance.mjs)\n');
  const size = /window_width/.test(video) ? '' : 'window_width = 1280\nwindow_height = 960\n';
  // The timed routes follow the game's own start (memory-card window, logos, movie): the quicker start stays off unless the
  // caller's TOML sets [mods.quick-start] itself.
  const game = /^\s*\[mods\.quick-start\]/m.test(configExtra) ? '' : '[mods.quick-start]\nauto_load_save = false\nskip_logos = false\nskip_opening_movie = false\n';
  fs.writeFileSync(path.join(dir, 'UserData', 'Config.toml'),
    `[paths]\ndvd_root = "${path.join(ROOT, 'data', 'extract').replaceAll('\\', '/')}"\n${game}[video]\n${size}${video}\n${configExtra}\n`);
  return dir;
}
