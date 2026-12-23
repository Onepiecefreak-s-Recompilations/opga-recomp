#!/usr/bin/env node
// Controls check: every control of the GameCube controller, from the host device to the game, with the default layout,
// after remapping on the F10 Controls page, and after a restart. Keyboard, mouse and emulated gamepads.
//
//   node tools/controls-check.mjs [case ...]     (default: all, about three minutes; name cases to run a part)
//
// Input goes in as SDL events: keys and mouse as pushed events, gamepads as SDL virtual joysticks with the USB ids of
// the real devices (runtime/src/hle/opga/virtual_pads.h). Remapping is done by clicking through the F10 page. What came
// out is read from the log: the PADStatus the game was given (read back from guest memory) and the game's own decoded
// input word, per port, and the icons the prompts were drawn with.
// Each case is a headless instance with a folder of its own (tools/instance.mjs), six at a time. Every case runs twice: the
// second start must still have the layout of the first. Logs: build/logs/controls/<case>.<run>.log. Exit 0 = all pass.
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { ROOT, NATIVE, INSTANCES, prepareInstance } from './instance.mjs';

const LOGS = path.join(ROOT, 'build', 'logs', 'controls');
const PARALLEL = 6;

// control: [PADStatus test (bytes of the guest entry), bits of the game's input word]
const s8 = (b) => (b > 127 ? b - 256 : b);
const button = (mask) => (p) => ((p[0] << 8) | p[1]) === mask;
const CONTROLS = {
  a: [button(0x0100), 0x8000], b: [button(0x0200), 0x10000], x: [button(0x0400), 0x20000], y: [button(0x0800), 0x40000],
  z: [button(0x0010), 0x80000],
  l: [(p) => button(0x0040)(p) && p[6] === 0xFF, 0x100010], r: [(p) => button(0x0020)(p) && p[7] === 0xFF, 0x200020],
  start: [button(0x1000), 0x40],
  dpad_up: [button(0x0008), 0x1], dpad_down: [button(0x0004), 0x2], dpad_left: [button(0x0001), 0x4], dpad_right: [button(0x0002), 0x8],
  stick_up: [(p) => s8(p[3]) >= 100, 0x80], stick_down: [(p) => s8(p[3]) <= -100, 0x100],
  stick_left: [(p) => s8(p[2]) <= -100, 0x200], stick_right: [(p) => s8(p[2]) >= 100, 0x400],
  cstick_up: [(p) => s8(p[5]) >= 100, 0x800], cstick_down: [(p) => s8(p[5]) <= -100, 0x1000],
  cstick_left: [(p) => s8(p[4]) <= -100, 0x2000], cstick_right: [(p) => s8(p[4]) >= 100, 0x4000],
};
const idle = (p) => p.slice(0, 8).every((b) => b === 0);

// ---------------------------------------------------------------- layouts
const KEYBOARD = {
  a: 'MOUSE_LEFT', b: 'MOUSE_RIGHT', x: 'KEY_F', y: 'KEY_Space', z: 'KEY_Tab', l: 'KEY_Q', r: 'KEY_E', start: 'KEY_Return',
  dpad_up: 'KEY_Up', dpad_down: 'KEY_Down', dpad_left: 'KEY_Left', dpad_right: 'KEY_Right',
  stick_up: 'KEY_W', stick_down: 'KEY_S', stick_left: 'KEY_A', stick_right: 'KEY_D',
  cstick_up: 'KEY_I', cstick_down: 'KEY_K', cstick_left: 'KEY_J', cstick_right: 'KEY_L',
};
const sticks = {
  stick_up: 'lefty-', stick_down: 'lefty+', stick_left: 'leftx-', stick_right: 'leftx+',
  cstick_up: 'righty-', cstick_down: 'righty+', cstick_left: 'rightx-', cstick_right: 'rightx+',
  dpad_up: 'dpup', dpad_down: 'dpdown', dpad_left: 'dpleft', dpad_right: 'dpright',
};
const XBOX = { a: 'a', b: 'x', x: 'b', y: 'y', z: 'rightshoulder', l: 'lefttrigger', r: 'righttrigger', start: 'start', ...sticks };
const SONY = { ...XBOX, b: 'b', x: 'x' };
// Remaps made on the F10 page: [control, input]. An input taken from another control leaves that one empty.
// One of each kind: button to button, button to trigger, trigger to button, stick to D-pad and D-pad to stick.
const PAD_REMAP = [['a', 'leftshoulder'], ['z', 'lefttrigger'], ['l', 'rightshoulder'], ['stick_up', 'dpup'], ['dpad_up', 'righty-'], ['start', 'back']];
const GC_REMAP = [['a', 'b'], ['x', 'a'], ['z', 'lefttrigger'], ['l', 'rightshoulder'], ['r', 'dpdown'], ['stick_up', 'dpup']];

// Every input of the Switch and Steam pads. <pad>-every binds each one to X in turn and presses it.
const FACE = ['a', 'b', 'x', 'y'], FULL = [...FACE, 'back', 'guide', 'start', 'leftstick', 'rightstick', 'leftshoulder', 'rightshoulder',
  'dpup', 'dpdown', 'dpleft', 'dpright', 'lefttrigger', 'righttrigger', ...['leftx', 'lefty', 'rightx', 'righty'].flatMap((a) => [`${a}-`, `${a}+`])];
const MINI = [...FACE, 'guide', 'start', 'leftstick', 'leftshoulder', 'rightshoulder', 'leftx-', 'leftx+', 'lefty-', 'lefty+'];
const PADDLES = ['paddle1', 'paddle2', 'paddle3', 'paddle4'];
const INPUTS = {
  switchpro: [...FULL, 'misc1'], switch2pro: [...FULL, 'misc1', 'misc2', 'paddle1', 'paddle2'], joycon2pair: [...FULL, 'misc1', 'misc2', 'paddle1', 'paddle2'], joyconpair: [...FULL, 'misc1', ...PADDLES],
  joyconleft: [...MINI, 'paddle2', 'paddle4'], joyconright: [...MINI, 'paddle1', 'paddle3'],
  steam1: [...FULL, 'paddle1', 'paddle2'], steam2: [...FULL, 'misc1', 'misc2', 'touchpad', ...PADDLES], steamdeck: [...FULL, 'misc1', 'misc2', 'touchpad', ...PADDLES],
};
const STYLE = { switchpro: 'switch', switch2pro: 'switch2', joycon2pair: 'switch2', joyconpair: 'switchpair', joyconleft: 'switchleft', joyconright: 'switchright', steam1: 'steam1', steam2: 'steam2', steamdeck: 'steam2' };
// The picture each input of these pads must have, by icon style.
function iconOf(style, input) {
  if (style === 'steam1') return /^left[xy]/.test(input) || input === 'leftstick' ? `pad ${input}` : `steam1 ${input}`;
  if (style === 'switchleft' || style === 'switchright') {
    if (/^left[xy]|^leftstick|shoulder$/.test(input)) return `switchmini ${input}`;
    return (style === 'switchright' && ['start', 'guide', 'misc2'].includes(input)) ? `switch ${input}` : `${style} ${input}`;
  }
  if (/^(dp|leftx|lefty|rightx|righty)|stick$/.test(input)) return `pad ${input}`;
  if (style === 'switch2' || style === 'switchpair') return input.startsWith('paddle') ? `${style} ${input}` : `switch ${input}`;
  return `${style} ${input}`;
}
const mini = { stick_up: 'lefty-', stick_down: 'lefty+', stick_left: 'leftx-', stick_right: 'leftx+' };
const JOYCON = (z) => ({ a: 'a', b: 'b', x: 'x', y: 'y', z, l: 'leftshoulder', r: 'rightshoulder', start: 'start', ...mini });
// A third entry is pressed first and must not be taken: a finger resting on a stick or a grip (the touch sensors).
const STEAM2_REMAP = [['a', 'paddle2', 'misc3'], ['b', 'touchpad', 'misc4'], ['x', 'misc2', 'misc5'], ['l', 'paddle3', 'misc6'], ['z', 'misc1'], ['stick_up', 'dpup'], ['start', 'paddle4'], ['r', 'paddle1']];
const DECK_REMAP = STEAM2_REMAP.map(([c, i, t]) => (t === 'misc5' || t === 'misc6' ? [c, i] : t ? [c, i, t] : [c, i]));
const newPad = (type, layout, remap) => ({ pads: type, layout, remap, family: STYLE[type], style: STYLE[type], icon: (input) => iconOf(STYLE[type], input) });

// The icons of the prompts: A, B, X, Y, L, R, stick.
const icons = (family, l) => (c) => {
  const name = l[c];
  if (name === undefined) return 'none';
  return /^(dp|leftx|lefty|rightx|righty)/.test(name) ? `pad ${name}` : `${family} ${name}`;
};
const padCase = (type, layout, remap, family, style = type) => ({ pads: type, layout, remap, family, style });
const CASES = {
  keyboard: { layout: KEYBOARD, keyboard: true },
  xbox360: padCase('xbox360', XBOX, PAD_REMAP, 'xbox'),
  xboxone: padCase('xboxone', XBOX, PAD_REMAP, 'xbox', 'xbox'),
  ps3: padCase('ps3', SONY, PAD_REMAP, 'ps'),
  ps4: padCase('ps4', SONY, PAD_REMAP, 'ps'),
  ps5: padCase('ps5', SONY, PAD_REMAP, 'ps'),
  gamecube: padCase('gamecube', XBOX, GC_REMAP, 'gc', 'gc'),
  switchpro: padCase('switchpro', SONY, PAD_REMAP, 'switch', 'switch'),
  switch2pro: newPad('switch2pro', SONY, [['a', 'paddle1'], ['b', 'paddle2'], ['y', 'misc2'], ...PAD_REMAP.slice(1)]),
  joycon2pair: newPad('joycon2pair', SONY, [['a', 'paddle1'], ['b', 'paddle2'], ['y', 'misc2'], ...PAD_REMAP.slice(1)]),
  joyconpair: newPad('joyconpair', SONY, [['a', 'paddle1'], ['b', 'paddle2'], ['x', 'paddle3'], ['y', 'paddle4'], ...PAD_REMAP.slice(1)]),
  joyconleft: newPad('joyconleft', JOYCON('paddle2'), [['a', 'b'], ['l', 'paddle4'], ['r', 'paddle2'], ['start', 'guide'], ['stick_up', 'lefty+']]),
  joyconright: newPad('joyconright', JOYCON('paddle1'), [['a', 'b'], ['l', 'paddle1'], ['r', 'paddle3'], ['start', 'guide'], ['stick_up', 'lefty+']]),
  steam1: newPad('steam1', SONY, [['a', 'paddle1'], ['b', 'paddle2'], ['x', 'rightstick'], ['l', 'dpleft'], ['stick_up', 'righty-'], ['z', 'lefttrigger'], ['start', 'back']]),
  steam2: newPad('steam2', SONY, STEAM2_REMAP),
  steamdeck: newPad('steamdeck', SONY, DECK_REMAP),
  ...Object.fromEntries(Object.keys(INPUTS).map((type) => [`${type}-every`, { pads: type, every: INPUTS[type], style: STYLE[type], icon: (input) => iconOf(STYLE[type], input) }])),
  ports: { pads: 'xbox360,ps4', ports: true },
  icons: { icons: true },
};

// ---------------------------------------------------------------- scripts
// A step: { do: input, t: seconds held, expect?: control or null (nothing must reach the game), port }
class Script {
  steps = [];
  now = 3;  // the startup cover is gone by then
  add(what, seconds, gap, expect, port = 0) { this.steps.push({ what, at: this.now, seconds, expect, port }); this.now = Math.round((this.now + seconds + gap) * 100) / 100; }
  // SDL holds the guide button down for at least 250 ms.
  press(what, expect, port) { this.add(what, what.endsWith('_guide') ? 0.35 : 0.12, expect === 'start' ? 0.6 : 0.16, expect, port); }  // START skips the boot screens: a load follows
  click(item) { this.add(`CLICK_${item}`, 0.25, 0.12); }
  open() { this.add('KEY_F10', 0.08, 0.15); this.click('menu.controls'); }
  close() { this.add('KEY_F10', 0.08, 0.2); }
  choose(combo, index) { this.click(combo); this.click(`choice.${index}`); }
  toString() { return this.steps.map((s) => `${s.at}:${s.what}:${s.seconds}`).join(';'); }
}
const pad = (n, name) => `PAD${n}_${name}`;

const KEY_REMAP = [
  ['a', 0, 'KEY_G'], ['b', 0, 'MOUSE_LEFT'], ['x', 1, 'WHEEL_DOWN'], ['y', 0, 'MOUSE_X1'], ['l', 0, 'KEY_Left Shift'], ['r', 0, 'KEY_Keypad 5'],
  ['start', 0, 'KEY_F'], ['stick_up', 0, 'KEY_Escape'], ['cstick_left', 1, 'KEY_Backspace'], ['z', 0, 'KEY_Y'],
];
// What the keyboard layout is after KEY_REMAP: input -> control, or null for an input that lost its control.
const KEY_AFTER = {
  KEY_G: 'a', MOUSE_LEFT: 'b', WHEEL_DOWN: 'x', MOUSE_X1: 'y', 'KEY_Left Shift': 'l', 'KEY_Keypad 5': 'r', KEY_F: 'start',
  KEY_Escape: 'stick_up', KEY_Backspace: 'cstick_left', KEY_J: 'cstick_left', KEY_Y: 'z', KEY_Return: null, KEY_Tab: null, KEY_W: null,
  MOUSE_RIGHT: null, KEY_Q: null, KEY_Down: 'dpad_down', WHEEL_UP: 'dpad_up', KEY_A: 'stick_left',
};
const KEY_ICONS = (c) => ({ a: 'Char 0047', b: 'Mouse Left', x: 'Wheel Down', y: 'Mouse Side 1', l: 'Key Left Shift', r: 'Key Keypad 5' })[c];

function remapped(c) {
  const layout = { ...c.layout };
  for (const [control, input] of c.remap) {
    for (const [other, name] of Object.entries(layout)) if (name === input) delete layout[other];
    layout[control] = input;
  }
  return layout;
}
function pressLayout(script, layout, n = 1, port = 0) {
  for (const [control, input] of Object.entries(layout)) script.press(pad(n, input), control, port);
}

function build(name, run) {
  const c = CASES[name], s = new Script();
  if (c.icons) { s.press('KEY_Space', 'y'); return s; }
  if (c.every) {
    if (run === 1) {
      s.open(); s.choose('device', 1);
      // The first four rounds start with X's own input taken elsewhere, so every bind is a change.
      for (const input of c.every) { s.click('bind.x.0'); s.press(pad(1, input), null); s.close(); s.press(pad(1, input), 'x'); s.open(); }
      s.close();
    } else s.press(pad(1, c.every.at(-1)), 'x');
    return s;
  }
  if (c.keyboard) {
    if (run === 1) {
      for (const [control, input] of Object.entries(KEYBOARD)) s.press(input, control);
      s.press('KEY_Escape', 'start'); s.press('WHEEL_UP', 'dpad_up'); s.press('WHEEL_DOWN', 'dpad_down');
      s.add('DRAG_12_0', 0.4, 0.2, 'cstick_right'); s.add('DRAG_0_-12', 0.4, 0.2, 'cstick_up'); s.press('MOUSE_MIDDLE', null);
      s.open(); s.press('KEY_Space', null); s.press('MOUSE_RIGHT', null);
      for (const [control, slot, input] of KEY_REMAP) { s.click(`bind.${control}.${slot}`); s.press(input, null); }
      s.choose('camera', 3);
      s.close();
    }
    for (const [input, control] of Object.entries(KEY_AFTER)) s.press(input, control);
    s.add('DRAG_12_0', 0.4, 0.2, null);
    if (run === 2) {
      s.open(); s.click('defaults'); s.close();
      for (const input of ['MOUSE_LEFT', 'KEY_W', 'KEY_Return', 'KEY_Escape']) s.press(input, { MOUSE_LEFT: 'a', KEY_W: 'stick_up' }[input] ?? 'start');
      s.press('KEY_G', null);
    }
  } else if (c.ports) {
    // Two gamepads and the keyboard. pads: 1 = Xbox 360 (port 1), 2 = PS4 (port 2).
    const at = (xbox, ps4, keyboard) => {
      for (const [input, port] of [[pad(1, 'a'), xbox], [pad(2, 'a'), ps4], ['KEY_Space', keyboard]]) s.press(input, port === null ? null : input === 'KEY_Space' ? 'y' : 'a', port ?? 0);
    };
    if (run === 1) {
      at(0, 1, 0);                                                                   // a gamepad and the keyboard share port 1
      s.open(); s.choose('port.3', 1); s.close(); at(2, 1, 0);                       // Xbox to port 3
      s.open(); s.choose('port.2', 1); s.close(); at(1, 2, 0);                       // Xbox to port 2: the two swap
      s.open(); s.choose('port.keyboard', 4); s.close(); at(1, 2, 3);                // keyboard to port 4
      s.open(); s.choose('port.3', 0); s.close(); at(1, null, 3);                    // PS4 off
      s.open(); s.choose('port.keyboard', 0); s.close(); at(1, null, null);          // keyboard off
      s.open(); s.choose('port.1', 2); s.choose('port.4', 1); s.choose('port.keyboard', 2); s.close();
    }                                                                                // PS4 port 1, keyboard port 2, Xbox port 4
    at(3, 0, 1);
  } else {
    if (run === 1) {
      pressLayout(s, c.layout);
      s.press('KEY_Space', 'y');                                                     // the keyboard on the same port
      s.press(pad(1, c.layout.a), 'a');
      s.open(); s.choose('device', 1);
      for (const [control, input, touch] of c.remap) { s.click(`bind.${control}.0`); if (touch) s.press(pad(1, touch), null); s.press(pad(1, input), null); }
      s.close();
    }
    const layout = remapped(c);
    pressLayout(s, layout);
    for (const input of Object.values(c.layout)) if (!Object.values(layout).includes(input)) s.press(pad(1, input), null);
    if (run === 2) {
      s.open(); s.choose('device', 1); s.click('defaults'); s.close();
      for (const control of ['a', 'l', 'z', 'stick_up'].filter((x) => c.layout[x])) s.press(pad(1, c.layout[control]), control);
    }
  }
  return s;
}

// ---------------------------------------------------------------- running
async function runOnce(name, run, dir) {
  const script = build(name, run);
  const env = { ...process.env, OPGA_PAD_SCRIPT: '', OPGA_INPUT_SCRIPT: script.toString(), OPGA_VIRTUAL_PADS: CASES[name].pads ?? '', OPGA_TEST_ICONS: CASES[name].icons ? '1' : '' };
  const log = path.join(LOGS, `${name}.${run}.log`);
  const text = await new Promise((resolve, reject) => {
    let out = '', done = false;
    const child = spawn(path.join(dir, 'opga-recomp.exe'), ['--headless'], { cwd: dir, env, windowsHide: true });
    const timer = setTimeout(() => child.kill(), (script.now + 25) * 1000);
    const read = (b) => {
      out += b;
      if (!done && out.includes('PAD: input script finished')) { done = true; setTimeout(() => child.kill(), 700); }
    };
    child.stdout.on('data', read); child.stderr.on('data', read);
    child.on('error', reject);
    child.on('exit', () => { clearTimeout(timer); resolve(out); });
  });
  fs.writeFileSync(log, text);
  return { script, text };
}

// Every key of a full keyboard and every control of every controller family has a picture of its own.
function judgeIcons(text, check) {
  const icons = new Map([...text.matchAll(/icon-test (.+) = (.+?)( \(no picture\))?\r?$/gm)].map((m) => [m[1], m[3] ? null : m[2]]));
  const char = (c) => `Char ${c.codePointAt(0).toString(16).toUpperCase().padStart(4, '0')}`;
  const LETTERS = [...'ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890'];
  const NAMED = ['Return', 'Escape', 'Backspace', 'Tab', 'Space', 'CapsLock', ...Array.from({ length: 12 }, (_, i) => `F${i + 1}`), 'PrintScreen', 'ScrollLock',
    'Pause', 'Insert', 'Home', 'PageUp', 'Delete', 'End', 'PageDown', 'Right', 'Left', 'Down', 'Up', 'Numlock', 'Keypad /', 'Keypad *', 'Keypad -', 'Keypad +',
    'Keypad Enter', ...Array.from({ length: 10 }, (_, i) => `Keypad ${i}`), 'Keypad .', 'Menu', 'Left Ctrl', 'Left Shift', 'Left Alt', 'Left Windows',
    'Right Ctrl', 'Right Shift', 'Right Alt', 'Right Windows'];   // SDL's names on Windows
  const US = { '-': '-', '=': '=', '[': '[', ']': ']', '\\': '\\', ';': ';', "'": "'", '`': '`', ',': ',', '.': '.', '/': '/' };
  const DE = { ...US, Y: 'Z', Z: 'Y', '-': 'ß', '=': '´', '[': 'Ü', ']': '+', '\\': '#', ';': 'Ö', "'": 'Ä', '`': '^', '/': '-', NonUSBackslash: '<' };
  for (const [layout, table] of [['us', US], ['de', DE]]) {
    for (const key of [...LETTERS, ...Object.keys(table)]) {
      const wanted = char((table[key] ?? key));
      check(`${layout} key ${key} shows ${wanted}`, icons.get(`${layout} ${key}`) === wanted, icons.get(`${layout} ${key}`));
    }
    for (const key of NAMED) check(`${layout} key ${key} has its own icon`, icons.get(`${layout} ${key}`) === `Key ${key}`, icons.get(`${layout} ${key}`));
  }
  for (const key of [...LETTERS, ...Object.keys(US), ...NAMED]) check(`active layout: ${key} has an icon`, icons.get(`active ${key}`) && icons.get(`active ${key}`) !== 'Key', icons.get(`active ${key}`));
  for (let b = 1; b <= 5; ++b) check(`mouse button ${b}`, icons.get(`mouse ${b}`)?.startsWith('Mouse '));
  for (let d = 0; d < 4; ++d) check(`wheel direction ${d}`, icons.get(`wheel ${d}`)?.startsWith('Wheel '));
  const sides = ['leftshoulder', 'rightshoulder', 'lefttrigger', 'righttrigger'], both = ['leftstick', 'rightstick', 'leftx-', 'leftx+', 'lefty-', 'lefty+', 'rightx-', 'rightx+', 'righty-', 'righty+', 'dpup', 'dpdown', 'dpleft', 'dpright'];
  const FAMILY = { xbox360: 'xbox', xbox: 'xbox', ps3: 'ps', ps4: 'ps', ps5: 'ps', gc: 'gc', switch: 'switch' };
  for (const [style, family] of Object.entries(FAMILY)) {
    const own = style === 'gc' ? ['a', 'b', 'x', 'y', 'start', 'rightshoulder', 'lefttrigger', 'righttrigger'] : ['a', 'b', 'x', 'y', 'back', 'start', 'guide', ...sides];
    for (const c of own) check(`${style} ${c} is drawn for its family`, [`${style} ${c}`, `${family} ${c}`].includes(icons.get(`${style} ${c}`)), icons.get(`${style} ${c}`));
    for (const c of both) check(`${style} ${c} has an icon`, icons.get(`${style} ${c}`) && icons.get(`${style} ${c}`) !== 'none', icons.get(`${style} ${c}`));
  }
  // The real Switch and Steam pads: SDL's own table for each USB id must name exactly the inputs this check presses on
  // the emulated one (beside the touch sensors), and each must have the picture made for it.
  const real = [...text.matchAll(/real-pad (\S+) ([0-9a-f]{4}:[0-9a-f]{4}) = (.*?)\r?$/gm)];
  check('14 real pads asked for', real.length === 14, `${real.length}`);
  const TOUCH = ['misc3', 'misc4', 'misc5', 'misc6'];
  for (const [, style, id, mapping] of real) {
    const names = [...mapping.matchAll(/(?:^|,)([a-z]+[0-9]?):[+-]?[abh][0-9]/g)].map((m) => m[1]).flatMap((n) => (/^(left|right)[xy]$/.test(n) ? [`${n}-`, `${n}+`] : [n]));
    // SDL lists paddle3 and paddle4 for a pair of Joy-Con 2, but its driver never sends them (SDL_hidapi_switch2.c).
    const inputs = names.filter((n) => !(style === 'steam2' && TOUCH.includes(n)) && !(id === '057e:2068' && /^paddle[34]$/.test(n)));
    const pressed = new Set(INPUTS[Object.keys(STYLE).find((t) => STYLE[t] === style)]);
    if (id === '057e:2066') pressed.add('misc2');           // Joy-Con 2: the C button
    const missing = [...pressed].filter((n) => !inputs.includes(n)), extra = inputs.filter((n) => !pressed.has(n));
    check(`${id}: SDL's inputs are the tested ones`, inputs.length > 0 && !missing.length && !extra.length, `missing ${missing} extra ${extra}; ${mapping}`);
    for (const n of inputs) check(`${id} ${n} has its own icon`, icons.get(`${style} ${n}`) === iconOf(style, n), `${icons.get(`${style} ${n}`)}, wanted ${iconOf(style, n)}`);
  }
  for (const style of ['xbox360', 'xbox', 'ps5']) for (const n of PADDLES) check(`${style} ${n} has an icon`, icons.get(`${style} ${n}`)?.endsWith(n), icons.get(`${style} ${n}`));
  const seen = [...icons.keys()].filter((k) => k.startsWith('control '));
  check('all 20 GameCube controls have an icon', seen.length === 20 && seen.every((k) => icons.get(k)), `${seen.length}`);
  check('no lookup ends without a picture', [...icons.values()].every((v) => v), [...icons].filter(([, v]) => !v).map(([k]) => k).join(', '));
}

function judge(name, run, { script, text }) {
  const results = [];
  const check = (what, ok, detail = '') => results.push({ what: `${name}.${run} ${what}`, ok: !!ok, detail });
  // One window of log lines per scripted input.
  const windows = [{ lines: [] }];
  for (const line of text.split(/\r?\n/)) {
    if (/PAD: input script .* at [\d.]+ s$/.test(line)) windows.push({ line, lines: [] });
    else windows.at(-1).lines.push(line);
  }
  const start = windows.shift().lines;
  // The game takes its input a frame after PADRead, later still while it loads: what it logs before the next PADRead
  // belongs to the input before.
  windows.forEach((w, i) => {
    const next = windows[i + 1]?.lines ?? [], cut = next.findIndex((l) => /PADRead port/.test(l));
    const late = next.slice(0, cut < 0 ? next.length : cut).filter((l) => /game input port/.test(l));
    w.lines.push(...late);
    if (late.length) windows[i + 1].lines = next.filter((l, n) => !(/game input port/.test(l) && (cut < 0 || n < cut)));
  });
  check('ran every scripted input', windows.length === script.steps.length && /input script finished/.test(text), `${windows.length} of ${script.steps.length}`);
  if (windows.length !== script.steps.length) return results;
  const seen = (w, port) => ({
    pads: w.lines.map((l) => l.match(new RegExp(`PADRead port ${port} at 0x[0-9A-F]+ = ((?:[0-9A-F]{2} ){12})`))).filter(Boolean).map((m) => m[1].trim().split(' ').map((h) => parseInt(h, 16))),
    games: w.lines.map((l) => l.match(new RegExp(`game input port ${port} = 0x([0-9A-F]{8})`))).filter(Boolean).map((m) => parseInt(m[1], 16)),
  });
  script.steps.forEach((step, i) => {
    const w = windows[i], where = `${step.what} at ${step.at} s`;
    const problem = w.lines.find((l) => /input script: (no item|unknown input)/.test(l));
    if (problem) { check(where, false, problem); return; }
    if (step.expect === undefined) return;
    for (let port = 0; port < 4; ++port) {
      const { pads, games } = seen(w, port);
      if (step.expect === null || port !== step.port) {
        if (pads.some((p) => !idle(p)) || games.some((g) => g !== 0)) check(`${where}: nothing on port ${port + 1}`, false, JSON.stringify({ pads, games }));
        continue;
      }
      const [status, word] = CONTROLS[step.expect];
      check(`${where}: ${step.expect} on port ${port + 1}, released`, pads.some(status) && pads.length > 0 && idle(pads.at(-1)) && games.includes(word) && games.at(-1) === 0,
        JSON.stringify({ pads: pads.map((p) => p.slice(0, 8).join(' ')), games: games.map((g) => g.toString(16)) }));
    }
    if (step.expect === null) check(`${where}: does nothing`, [0, 1, 2, 3].every((p) => { const s = seen(w, p); return s.pads.every(idle) && s.games.every((g) => g === 0); }));
  });

  if (CASES[name].icons) { judgeIcons(text, check); return results; }

  // The prompts: the last icons drawn, and the icons after each change of device.
  const c = CASES[name];
  const prompts = text.split(/\r?\n/).filter((l) => /button_prompts: port/.test(l)).map((l) => l.replace(/.*button_prompts: /, ''));
  const want = (label, source, icon, stick) => {
    const list = ['A', 'B', 'X', 'Y', 'L', 'R'].map((b) => `${b}=${icon(b.toLowerCase())}`).join(', ');
    const line = `${source}: ${list}, stick=${stick}`;
    check(`prompts ${label}`, prompts.includes(line), `wanted "${line}"; drawn: ${prompts.join(' | ')}`);
  };
  if (c.every) {
    // X was drawn with each input's picture in turn; run 2 still has the last one.
    for (const input of run === 1 ? c.every : c.every.slice(-1)) check(`prompt shows ${input}`, prompts.some((l) => l.startsWith(`port 0 ${c.style}:`) && l.includes(`, X=${c.icon(input)},`)), `wanted ${c.icon(input)}; ${prompts.slice(-2).join(' | ')}`);
    return results;
  }
  if (c.keyboard) {
    const letter = (k) => `Char ${k.charCodeAt(0).toString(16).toUpperCase().padStart(4, '0')}`;
    if (run === 1) want('default', 'port 0 keyboard', (b) => ({ a: 'Mouse Left', b: 'Mouse Right', x: letter('F'), y: 'Key Space', l: letter('Q'), r: letter('E') })[b], ['W', 'S', 'A', 'D'].map(letter).join('/'));
    want('remapped', 'port 0 keyboard', KEY_ICONS, ['Key Escape', letter('S'), letter('A'), letter('D')].join('/'));
  } else if (!c.ports) {
    // SDL has no type of its own for Steam pads; those go by their USB ids.
    const type = { switch2pro: 'switchpro', joycon2pair: 'joyconpair', steam1: 'standard', steam2: 'standard', steamdeck: 'standard' }[name] ?? name;
    check(`SDL recognises the pad as ${type}`, new RegExp(`virtual pad 1 = ${name} .*SDL type ${type}\\)`).test(text) && /Added controller/.test(text), start.find((l) => /virtual pad/.test(l)));
    const gc = name === 'gamecube';
    if (run === 1) {
      want('default', `port 0 ${c.style}`, gc ? () => 'game' : c.icon ? (b) => c.icon(c.layout[b]) : icons(c.family, c.layout), gc ? 'game' : `${c.style.match(/^switch(left|right)$/) ? 'switchmini' : 'pad'} leftstick*`);
      check('prompts follow the keyboard and back', prompts.some((l) => l.startsWith('port 0 keyboard')) && prompts.at(-1).startsWith(`port 0 ${c.style}`), prompts.map((l) => l.split(':')[0]).join(' > '));
    }
    const layout = remapped(c);
    const icon = c.icon ? (b) => (layout[b] ? c.icon(layout[b]) : 'none') : icons(c.family, layout);
    if (c.icon) {
      const stick = ['stick_up', 'stick_down', 'stick_left', 'stick_right'].map(icon).join('/');
      want('remapped', `port 0 ${c.style}`, icon, stick);
      return results;
    }
    want('remapped', `port 0 ${c.style}`, (b) => (gc && layout[b] === c.layout[b] ? 'game' : icon(b)), [icon('stick_up'), ...['lefty+', 'leftx-', 'leftx+'].map((d) => `${gc ? 'gc' : 'pad'} ${d}`)].join('/'));
  }
  return results;
}

const wanted = process.argv.slice(2);
for (const n of wanted) if (!CASES[n]) { console.error(`unknown case ${n}; cases: ${Object.keys(CASES).join(' ')}`); process.exit(2); }
fs.mkdirSync(LOGS, { recursive: true });
const queue = wanted.length ? wanted : Object.keys(CASES), all = [];
const started = Date.now();
await Promise.all(Array.from({ length: PARALLEL }, async () => {
  for (let name; (name = queue.shift());) {
    const dir = prepareInstance(name);
    for (const run of [1, 2]) all.push(...judge(name, run, await runOnce(name, run, dir)));
    fs.copyFileSync(path.join(dir, 'UserData', 'Config.toml'), path.join(LOGS, `${name}.Config.toml`));
  }
}));
fs.rmSync(INSTANCES, { recursive: true, force: true });
const failed = all.filter((r) => !r.ok);
for (const r of failed) console.log(`FAIL  ${r.what}  ${r.detail.slice(0, 700)}`);
fs.writeFileSync(path.join(LOGS, 'summary.json'), JSON.stringify({ at: new Date().toISOString(), exeMtimeMs: fs.statSync(path.join(NATIVE, 'opga-recomp.exe')).mtimeMs, passed: all.length - failed.length, total: all.length, results: all }, null, 1));
console.log(`[controls-check] ${all.length - failed.length}/${all.length} checks pass (${Math.round((Date.now() - started) / 1000)} s)`);
process.exit(failed.length ? 1 : 0);
