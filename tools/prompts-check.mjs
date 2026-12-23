#!/usr/bin/env node
// Shows the button prompts and the F10 Controls page for every kind of device, for a look by eye.
//   node tools/prompts-check.mjs [page] [game] [wheel] [case ...]
// page: the F10 page (15 s). game: Training to Pause > Command Chart, then a Secret Attack clash, played with each
// device's own buttons (about 2 minutes, the way through the menus; all cases side by side).
// wheel: every cutout of the Secret Attack wheel in the clash (about 2 minutes).
// Screenshots and logs: build/logs/controls/prompts/<case>_<second>.png, <case>.log. Windows only (PrintWindow).
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { ROOT, INSTANCES, prepareInstance } from './instance.mjs';

const OUT = path.join(ROOT, 'build', 'logs', 'controls', 'prompts');
const PAGE_CLICK = (...items) => ['5:KEY_F10:0.1', '5.4:CLICK_menu.controls:0.4', ...items.map((it, i) => `${6.2 + i * 0.6}:CLICK_${it}:0.4`)].join(';');
// Menu route to Training with Luffy against a CPU that does nothing (pad script, port 1).
const ROUTE = '8:LEFT:0.2;9:A:0.2;16:START:0.2;20:A:0.2;30:START:0.2;34:A:0.2;44:START:0.2;47:DOWN:0.15;48:A:0.2;52:DOWN:0.15;53.5:DOWN:0.15;55:DOWN:0.15;56.5:A:0.2;' +
  [61, 65, 69, 73, 77, 81, 85, 89].map((t) => `${t}:A:0.2`).join(';') + ';94:START:0.2;96:A:0.2;99:RIGHT:0.15;101:RIGHT:0.15;106:START:0.2';
const WHEEL_SHOTS = [118.8, 119.6, 120.4];
const GAME_SHOTS = [97.8, 100.4, 102.6, 106, 117.6, 118.4, 119.2, 120, 121];
// The chart is open from 97 s. At 103.5 s a key is pressed (the prompts follow it), then the device again.
const play = (right, l, x, a, key) => [`92:${l}:0.1`, `103.5:${key}:0.1`, `107.5:${l}:0.1`, `108.5:${right}:3.6`, `112.6:${l}:1.6`, `112.75:${x}:0.12`, `113:${x}:0.12`, `113.25:${a}:0.12`].join(';');
const REMAP = '[keyboard]\na = ["G"]\nb = ["Mouse Side 1"]\nx = ["Y"]\ny = ["Wheel Up"]\nl = ["Left Shift"]\nr = ["Keypad 5"]\nstick_up = ["Up"]\nstick_down = ["Down"]\nstick_left = ["Left"]\nstick_right = ["Right"]\n';
// The wheel with other buttons on Strength (B), Wisdom (Y) and Technique (X), bound on the F10 page before the route
// starts: together every cutout, and the flat and notched ones on Technique, where the emblem has a ring of its own.
const wheel = (pads, b, y, x) => ({
  pads,
  input: ['3:KEY_F10:0.1', '3.4:CLICK_menu.controls:0.3', '3.9:CLICK_device:0.3', '4.4:CLICK_choice.1:0.3',
    ...[['b', b], ['y', y], ['x', x]].flatMap(([control, input], i) => [`${5 + i * 0.8}:CLICK_bind.${control}.0:0.3`, `${(5.4 + i * 0.8).toFixed(1)}:PAD1_${input}:0.15`]),
    '7.5:KEY_F10:0.1', play('PAD1_leftx+', 'PAD1_lefttrigger', `PAD1_${x}`, 'PAD1_a', 'KEY_J')].join(';'),
});
const keys = (b, y, x, script) => ({ config: `[keyboard]\nb = ["${b}"]\ny = ["${y}"]\nx = ["${x}"]\n`, input: play('KEY_D', 'KEY_Q', script, 'MOUSE_LEFT', 'KEY_J') });
const CASES = {
  wheel: {
    pill: wheel('xbox360', 'leftshoulder', 'dpup', 'start'),
    plate: wheel('ps4', 'dpleft', 'rightshoulder', 'touchpad'),
    cross: wheel('steam2', 'paddle2', 'touchpad', 'dpdown'),
    triggers: wheel('switchpro', 'righttrigger', 'misc1', 'leftshoulder'),
    beans: wheel('gamecube', 'b', 'x', 'y'),
    space: keys('Space', 'Mouse Side 1', 'Left Shift', 'KEY_Left Shift'),
    widekey: keys('F5', 'Mouse Right', 'Space', 'KEY_Space'),
  },
  page: {
    keyboard: { input: PAGE_CLICK() },
    capture: { input: PAGE_CLICK('bind.a.0') },
    xbox: { pads: 'xbox360,ps5', input: PAGE_CLICK('device', 'choice.1') },
    playstation: { pads: 'xbox360,ps5', input: PAGE_CLICK('device', 'choice.2') },
    gamecube: { pads: 'gamecube', input: PAGE_CLICK('device', 'choice.1') },
    switchpro: { pads: 'switchpro', input: PAGE_CLICK('device', 'choice.1') },
    joyconleft: { pads: 'joyconleft', input: PAGE_CLICK('device', 'choice.1') },
    steam1: { pads: 'steam1', input: PAGE_CLICK('device', 'choice.1') },
    steam2: { pads: 'steam2', input: PAGE_CLICK('device', 'choice.1') },
    small: { video: 'window_width = 854\nwindow_height = 480\n', input: PAGE_CLICK() },
  },
  game: {
    switchpro: { pads: 'switchpro', input: play('PAD1_leftx+', 'PAD1_lefttrigger', 'PAD1_x', 'PAD1_a', 'KEY_J') },
    steam1: { pads: 'steam1', input: play('PAD1_leftx+', 'PAD1_lefttrigger', 'PAD1_x', 'PAD1_a', 'KEY_J') },
    steam2: { pads: 'steam2', input: play('PAD1_leftx+', 'PAD1_lefttrigger', 'PAD1_x', 'PAD1_a', 'KEY_J') },
    keyboard: { input: play('KEY_D', 'KEY_Q', 'KEY_F', 'MOUSE_LEFT', 'KEY_J') },
    remapped: { config: REMAP, input: play('KEY_Right', 'KEY_Left Shift', 'KEY_Y', 'KEY_G', 'KEY_J') },
    xbox360: { pads: 'xbox360', input: play('PAD1_leftx+', 'PAD1_lefttrigger', 'PAD1_b', 'PAD1_a', 'KEY_J') },
    ps4: { pads: 'ps4', input: play('PAD1_leftx+', 'PAD1_lefttrigger', 'PAD1_x', 'PAD1_a', 'KEY_J') },
    gamecube: { pads: 'gamecube', input: play('PAD1_leftx+', 'PAD1_lefttrigger', 'PAD1_b', 'PAD1_a', 'KEY_J') },
  },
};

const args = process.argv.slice(2), sets = Object.keys(CASES).filter((s) => !args.some((a) => CASES[a]) || args.includes(s));
const names = args.filter((a) => !CASES[a]);
fs.mkdirSync(OUT, { recursive: true });
for (const set of sets) {
  await Promise.all(Object.entries(CASES[set]).filter(([n]) => !names.length || names.includes(n)).map(async ([name, c]) => {
    const id = `${set}-${name}`, dir = prepareInstance(id, c.config, c.video);
    for (const f of fs.readdirSync(OUT)) if (f.startsWith(`${id}_`)) fs.rmSync(path.join(OUT, f));
    const env = { ...process.env, OPGA_PAD_SCRIPT: set !== 'page' ? ROUTE : '', OPGA_INPUT_SCRIPT: c.input, OPGA_VIRTUAL_PADS: c.pads ?? '' };
    const log = fs.openSync(path.join(OUT, `${id}.log`), 'w');
    const child = spawn(path.join(dir, 'opga-recomp.exe'), [], { cwd: dir, env, stdio: ['ignore', log, log] });
    const times = { game: GAME_SHOTS, wheel: WHEEL_SHOTS }[set] ?? [9.5];
    const shots = spawn('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'capture-window.ps1'), '-Id', child.pid, '-Times', times.join(','), '-Prefix', path.join(OUT, `${id}_`)], { stdio: 'ignore', windowsHide: true });
    await new Promise((r) => shots.on('exit', r));
    child.kill();
    await new Promise((r) => (child.exitCode !== null || child.signalCode !== null ? r() : child.on('exit', r)));
    fs.closeSync(log);
  }));
}
for (const set of sets) for (const name of Object.keys(CASES[set])) fs.rmSync(path.join(INSTANCES, `${set}-${name}`), { recursive: true, force: true });
console.log(fs.readdirSync(OUT).filter((f) => f.endsWith('.png')).join('\n'));
