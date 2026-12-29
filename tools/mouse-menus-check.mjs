#!/usr/bin/env node
// Menu pointer check (opga-recomp issue 4: runtime/src/mouse_pointer.cpp, runtime/src/hle/opga/mouse_menus.cpp).
//
//   node tools/mouse-menus-check.mjs <case> [...]       (cases below; "all" runs every case)
//
// Each case is one windowed run of build/native/opga-recomp.exe through tools/run.ps1 with the quicker start, on a copy
// of the developer's memory card (build/native/UserData/USA is moved aside and put back afterwards, so the run cannot
// change it). Input goes in as SDL events (OPGA_INPUT_SCRIPT): MOVE_<x>_<y> moves the mouse to window pixels,
// MOUSE_LEFT clicks, KEY_<name> presses a key. The window is 1280 x 720 and the game's picture fills it. With native
// widescreen (on, as by default) the game's 0-1 layout is the 4:3 box in the middle (s = (4/3) / (16/9) = 0.75), so a
// point at layout fraction (fx, fy) is window pixel (1280 (0.5 + (fx - 0.5) s), 720 fy).
// The runtime logs every menu the pointer meets ("mouse: menu <name> <work> selected <n> items i:x0,y0,x1,y1 ..."), every
// item pointed at and every click; a case passes when all of its expected log lines appear, in order.
// Artifacts: build/logs/mouse/<case>.log and <case>_<s>.png.
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT = path.join(ROOT, 'build', 'logs', 'mouse');
const USA = path.join(ROOT, 'build', 'native', 'UserData', 'USA');
const BACKUP = `${USA}.mouse-backup`;
const W = 1280, H = 720;
const S = (4 / 3) / (W / H);
const at = (fx, fy) => `MOVE_${Math.round(W * (0.5 + (fx - 0.5) * S))}_${Math.round(H * fy)}`;

// t: seconds after start. expect: regexes that must match log lines in this order.
export const CASES = {

  // Main menu (the 0xB8 list with model labels): pointing selects, a click beside the menu does nothing, a click on
  // Options opens Options.
  mainmenu: {
    seconds: 36, shots: [17, 20, 23, 26, 33],
    script: ['14:KEY_Return', `18:${at(0.3, 0.64)}`, `18.5:${at(0.31, 0.645)}`, `21:${at(0.2, 0.53)}`,
      `24:${at(0.8, 0.5)}`, '25:MOUSE_LEFT', `27:${at(0.25, 0.76)}`, '29:MOUSE_LEFT'],
    expect: [/mouse: menu SecondListView \w+ selected 0/, /pointed at item 3/, /pointed at item 2/, /pointed at item 4/,
      /click on item 4/, /accepts item 4/, /mouse: menu SecondListView/],
  },
  // Mouse only: main menu -> Grand Battle -> Versus -> Single Player -> the rules page.
  battlemenus: {
    seconds: 40, shots: [22, 26, 30, 37],
    script: ['14:KEY_Return', `18:${at(0.25, 0.42)}`, '18.5:MOUSE_LEFT', `23:${at(0.5, 0.2)}`, '23.5:MOUSE_LEFT',
      `27:${at(0.45, 0.42)}`, '27.5:MOUSE_LEFT'],
    expect: [/click on item 1/, /accepts item 1/, /click on item 0/, /accepts item 0/, /click on item 1/, /accepts item 1/],
  },
  // Mouse only, on to the character select: Proceed! on the rules page.
  charselect: {
    seconds: 46, shots: [36, 40, 44],
    script: ['14:KEY_Return', `18:${at(0.25, 0.42)}`, '18.5:MOUSE_LEFT', `23:${at(0.5, 0.2)}`, '23.5:MOUSE_LEFT',
      `27:${at(0.45, 0.42)}`, '27.5:MOUSE_LEFT', `32:${at(0.57, 0.21)}`, '32.5:MOUSE_LEFT', `38:${at(0.6, 0.5)}`,
      `38.5:${at(0.61, 0.5)}`],
    expect: [/click on item 0/, /accepts item 0/, /mouse: menu SecondListView/],
  },
  // Mouse only, through the picks: Luffy, his costume list, the supports.
  picks: {
    seconds: 60, shots: [41, 45, 49, 53, 57],
    script: ['14:KEY_Return', `18:${at(0.25, 0.42)}`, '18.5:MOUSE_LEFT', `23:${at(0.5, 0.2)}`, '23.5:MOUSE_LEFT',
      `27:${at(0.45, 0.42)}`, '27.5:MOUSE_LEFT', `32:${at(0.57, 0.21)}`, '32.5:MOUSE_LEFT', `38:${at(0.37, 0.386)}`,
      '38.5:MOUSE_LEFT', `43:${at(0.2, 0.36)}`, `43.5:${at(0.21, 0.36)}`],
    expect: [/CellListView \w+ click on item 2/, /CellListView \w+ accepts item 2/],
  },
  // On into a fight (the rest of the picks and the stage as plain A presses: a key hides the pointer first, and a
  // hidden pointer leaves the left button to the game), then the pause menu: no arrow in the fight, rows followed in
  // the pause menu.
  pause: {
    seconds: 124, shots: [65, 90, 97, 104, 110, 120],
    script: ['14:KEY_Return', `18:${at(0.25, 0.42)}`, '18.5:MOUSE_LEFT', `23:${at(0.5, 0.2)}`, '23.5:MOUSE_LEFT',
      `27:${at(0.45, 0.42)}`, '27.5:MOUSE_LEFT', `32:${at(0.57, 0.21)}`, '32.5:MOUSE_LEFT', `38:${at(0.37, 0.386)}`,
      '38.5:MOUSE_LEFT', `42:${at(0.2, 0.33)}`, '42.5:MOUSE_LEFT',
      '46:KEY_P', '46.5:MOUSE_LEFT', '50.5:MOUSE_LEFT', '54:KEY_Return', '58.5:MOUSE_LEFT',
      '62.5:MOUSE_LEFT', `64.5:${at(0.157, 0.64)}`, `65:${at(0.16, 0.64)}`, '66.5:MOUSE_LEFT', '70.5:MOUSE_LEFT',
      `88:${at(0.5, 0.5)}`, `89:${at(0.52, 0.5)}`, '95:KEY_Return', `100:${at(0.45, 0.6)}`, `100.5:${at(0.46, 0.6)}`,
      `106:${at(0.45, 0.45)}`, `106.5:${at(0.46, 0.45)}`, '112:MOUSE_LEFT', `116:${at(0.65, 0.42)}`,
      `116.5:${at(0.655, 0.42)}`, `119:${at(0.65, 0.5)}`, '119.5:MOUSE_LEFT'],
    expect: [/CellListView \w+ pointed at item 2/, /CellListView \w+ click on item 2/, /CellListView \w+ accepts item 2/,
      /mouse: menu PauseList/, /PauseList \w+ pointed at item/, /PauseList \w+ click on item/, /PauseList \w+ accepts item/,
      /PauseSelector \w+ pointed at item 0/, /PauseSelector \w+ click on item 1/, /PauseSelector \w+ accepts item 1/],
  },
  // Options > Memory Card: its list, then "Save data?" (ConfirmMessage, a modal window): point at YES, click NO.
  confirm: {
    seconds: 48, shots: [26, 34, 40, 46],
    script: ['14:KEY_Return', `18:${at(0.25, 0.76)}`, '18.5:MOUSE_LEFT', `22:${at(0.3, 0.31)}`, `22.5:${at(0.305, 0.31)}`,
      `24:${at(0.3, 0.57)}`, '24.5:MOUSE_LEFT', `28:${at(0.65, 0.52)}`, '28.5:MOUSE_LEFT', `33:${at(0.35, 0.65)}`,
      `33.5:${at(0.355, 0.65)}`, `36:${at(0.65, 0.65)}`, '36.5:MOUSE_LEFT'],
    expect: [/click on item 5/, /accepts item 5/, /click on item 0/, /accepts item 0/,
      /mouse: menu ConfirmMessage/, /ConfirmMessage \w+ pointed at item 0/, /ConfirmMessage \w+ click on item 1/,
      /ConfirmMessage \w+ accepts item 1/],
  },
  // The pause menu's Command Chart: its page arrows turn the page with a click.
  chart: {
    seconds: 112, shots: [102, 108],
    script: ['14:KEY_Return', `18:${at(0.25, 0.42)}`, '18.5:MOUSE_LEFT', `23:${at(0.5, 0.2)}`, '23.5:MOUSE_LEFT',
      `27:${at(0.45, 0.42)}`, '27.5:MOUSE_LEFT', `32:${at(0.57, 0.21)}`, '32.5:MOUSE_LEFT', `38:${at(0.37, 0.386)}`,
      '38.5:MOUSE_LEFT', `42:${at(0.2, 0.33)}`, '42.5:MOUSE_LEFT',
      '46:KEY_P', '46.5:MOUSE_LEFT', '50.5:MOUSE_LEFT', '54:KEY_Return', '58.5:MOUSE_LEFT',
      '62.5:MOUSE_LEFT', '66.5:MOUSE_LEFT', '70.5:MOUSE_LEFT',
      '92:KEY_Return', `96:${at(0.45, 0.378)}`, '96.5:MOUSE_LEFT', `104:${at(0.92, 0.07)}`, '104.5:MOUSE_LEFT'],
    expect: [/PauseList \w+ click on item 0/, /PauseList \w+ accepts item 0/, /mouse: menu CommandChart/,
      /CommandChart \w+ click on item 1/, /game input port 0 = 0x00000008/],
  },
  // Character select -> DATA1 -> Password Input: point at letters, type one with a click, CANCEL.
  password: {
    seconds: 64, shots: [48, 54, 60],
    script: ['14:KEY_Return', `18:${at(0.25, 0.42)}`, '18.5:MOUSE_LEFT', `23:${at(0.5, 0.2)}`, '23.5:MOUSE_LEFT',
      `27:${at(0.45, 0.42)}`, '27.5:MOUSE_LEFT', `32:${at(0.57, 0.21)}`, '32.5:MOUSE_LEFT', `38:${at(0.37, 0.8)}`,
      '38.5:MOUSE_LEFT', `42:${at(0.2, 0.36)}`, `42.5:${at(0.21, 0.36)}`, `46:${at(0.23, 0.33)}`, '46.5:MOUSE_LEFT',
      `50:${at(0.05, 0.43)}`, '50.5:MOUSE_LEFT', `56:${at(0.8, 0.705)}`, '56.5:MOUSE_LEFT'],
    expect: [/CellListView \w+ click on item 6/, /mouse: menu NameInput/, /NameInput \w+ click on item 7/,
      /NameInput \w+ accepts item 7/, /NameInput \w+ click on item 28/, /NameInput \w+ accepts item 28/,
      /NameInput \w+ click on item 1/, /NameInput \w+ accepts item 1/],
  },
  // Treasure (Music and Gallery are still locked on the developer's card): the main list, Character, its entries and
  // face wheel, then the Voice entry's scroll list.
  treasure: {
    seconds: 60, shots: [26, 32, 38, 46, 56],
    script: ['14:KEY_Return', `18:${at(0.25, 0.53)}`, '18.5:MOUSE_LEFT', `23:${at(0.285, 0.36)}`, `23.5:${at(0.29, 0.36)}`,
      `25:${at(0.285, 0.279)}`, '25.5:MOUSE_LEFT', `31:${at(0.285, 0.44)}`, `31.5:${at(0.29, 0.44)}`,
      `34:${at(0.84, 0.76)}`, '34.5:MOUSE_LEFT', `40:${at(0.285, 0.36)}`, '40.5:MOUSE_LEFT', `46:${at(0.285, 0.6)}`,
      `46.5:${at(0.29, 0.6)}`, `50:${at(0.285, 0.45)}`, `50.5:${at(0.29, 0.45)}`],
    expect: [/mouse: menu TreasureMain/, /TreasureMain \w+ pointed at item 1/, /TreasureMain \w+ click on item 0/,
      /mouse: menu TreasureCharEntries/, /TreasureCharEntries \w+ pointed at item/, /TreasureWheel \w+ click on item/],
  },
  // Treasure with Music and Gallery opened for the test (OPGA_TEST_TREASURE_OPEN=1, memory only): the Music scroll
  // list (point at rows, click one), back, the Gallery menu.
  treasurelists: {
    seconds: 52, shots: [27, 32, 38, 48], env: { OPGA_TEST_TREASURE_OPEN: '1' },
    script: ['14:KEY_Return', `18:${at(0.25, 0.53)}`, '18.5:MOUSE_LEFT', `23:${at(0.285, 0.359)}`, '23.5:MOUSE_LEFT',
      `28:${at(0.285, 0.6)}`, `28.5:${at(0.29, 0.6)}`, `31:${at(0.285, 0.45)}`, `31.5:${at(0.29, 0.45)}`, '33:MOUSE_LEFT',
      '37:MOUSE_RIGHT', '39.5:MOUSE_RIGHT', `43:${at(0.285, 0.44)}`, '43.5:MOUSE_LEFT', `47:${at(0.285, 0.36)}`, `47.5:${at(0.29, 0.36)}`],
    expect: [/TreasureMain \w+ click on item 1/, /TreasureMain \w+ accepts item 1/, /mouse: menu TreasureScroll/,
      /TreasureScroll \w+ click on item/, /TreasureScroll \w+ accepts item/,
      /TreasureMain \w+ click on item 2/, /mouse: menu TreasureGallery/, /TreasureGallery \w+ pointed at item 1/],
  },
  // Card Collection: the set choice, then the album (point at cards, click the right page corner).
  cards: {
    seconds: 50, shots: [24, 30, 36, 44],
    script: ['14:KEY_Return', `18:${at(0.3, 0.64)}`, '18.5:MOUSE_LEFT', `25:${at(0.27, 0.6)}`, `25.5:${at(0.28, 0.6)}`,
      `27:${at(0.27, 0.375)}`, '27.5:MOUSE_LEFT', `33:${at(0.3, 0.6)}`, `33.5:${at(0.31, 0.6)}`, `36:${at(0.55, 0.35)}`,
      `36.5:${at(0.56, 0.35)}`, `40:${at(0.92, 0.48)}`, '40.5:MOUSE_LEFT'],
    expect: [/mouse: menu CardCollection/, /CardCollection \w+ pointed at item 1/, /CardCollection \w+ click on item 0/,
      /CardCollection \w+ pointed at item 3/, /CardCollection \w+ pointed at item 6/, /CardCollection \w+ click on item 13/,
      /game input port 0 = 0x00200020/],
  },
  // Grand Adventure: the captain row (items in one row: left / right), Luffy's intro pages (nothing to choose: a click
  // stays a plain A), the sea map.
  adventure: {
    seconds: 70, shots: [27, 34, 50, 58, 66],
    script: ['14:KEY_Return', `18:${at(0.25, 0.29)}`, '18.5:MOUSE_LEFT', `24:${at(0.28, 0.84)}`, `24.5:${at(0.285, 0.84)}`,
      `28:${at(0.15, 0.84)}`, '28.5:MOUSE_LEFT', '34:MOUSE_LEFT', '37:MOUSE_LEFT', '40:MOUSE_LEFT', '43:MOUSE_LEFT',
      `52:${at(0.5, 0.5)}`, `52.5:${at(0.505, 0.5)}`],
    expect: [/mouse: menu SecondListView/, /pointed at item 1 \(selected 0\)/, /pointed at item 0 \(selected 1\)/,
      /click on item 0/, /mouse: menu SeaMap/],
  },
  // The same way to the sea map, then: point at a port (the cursor glides there), right click for the map menu
  // (KSMenuCursor), point at its rows, click World Map, point at a cell.
  seamap: {
    seconds: 85, shots: [56, 62, 68, 74, 82],
    script: ['14:KEY_Return', `18:${at(0.25, 0.29)}`, '18.5:MOUSE_LEFT', `28:${at(0.15, 0.84)}`, '28.5:MOUSE_LEFT',
      '34:MOUSE_LEFT', '37:MOUSE_LEFT', '40:MOUSE_LEFT', '43:MOUSE_LEFT',
      `52:${at(0.62, 0.31)}`, `52.5:${at(0.625, 0.31)}`, '58:MOUSE_RIGHT', `63:${at(0.2, 0.35)}`, `63.5:${at(0.21, 0.35)}`,
      `66:${at(0.2, 0.25)}`, '66.5:MOUSE_LEFT', `72:${at(0.5, 0.5)}`, `72.5:${at(0.505, 0.5)}`, `76:${at(0.3, 0.5)}`,
      `76.5:${at(0.305, 0.5)}`],
    expect: [/mouse: menu SeaMap/, /SeaMap \w+ pointed at item 1/, /mouse: menu MenuCursorView/,
      /MenuCursorView \w+ pointed at item/, /MenuCursorView \w+ click on item 0/, /mouse: menu WorldMap/],
  },
  // A click on a port of the sea map: the cursor glides there and A opens the port.
  seaport: {
    seconds: 66, shots: [54, 60],
    script: ['14:KEY_Return', `18:${at(0.25, 0.29)}`, '18.5:MOUSE_LEFT', `28:${at(0.15, 0.84)}`, '28.5:MOUSE_LEFT',
      '34:MOUSE_LEFT', '37:MOUSE_LEFT', '40:MOUSE_LEFT', '43:MOUSE_LEFT', `52:${at(0.62, 0.31)}`, '52.5:MOUSE_LEFT'],
    expect: [/mouse: menu SeaMap/, /SeaMap \w+ click on item 1/, /SeaMap \w+ accepts item 1/],
  },
  // Grand Adventure's RESET list (KSAdvPartySel mode 1, the fighter step of the battle's fighter select): a click on
  // RESET in the captain row, then pointing at fighters (only pointing: A there asks to erase a fighter's data). RESET
  // opens only when some fighter has joined a crew: OPGA_TEST_RESET_OPEN=1 marks all of them, in memory only.
  reset: {
    env: { OPGA_TEST_RESET_OPEN: '1' },
    seconds: 46, shots: [33, 37, 41],
    script: ['14:KEY_Return', `18:${at(0.25, 0.29)}`, '18.5:MOUSE_LEFT', `24:${at(0.95, 0.84)}`, `24.5:${at(0.951, 0.84)}`,
      '28.5:MOUSE_LEFT', `34:${at(0.3, 0.45)}`, `34.3:${at(0.301, 0.451)}`, `38:${at(0.5, 0.6)}`, `38.3:${at(0.501, 0.601)}`],
    expect: [/SecondListView \w+ click on item 5/, /SecondListView \w+ accepts item 5/, /mouse: menu PartySelFighter \w+ selected 2 items 0:0\.021,0\.206,0\.105,0\.309 1:0\.021,0\.310/,
      /PartySelFighter \w+ pointed at item 20 \(selected 2\)/],
  },
  // On into the port's battle: a click on its panel (a plain A), a click on Luffy's portrait in the fighter select
  // (KSAdvPartySel: the screen draws the portraits, the hit areas are circles around the list's cursor positions), a
  // click on his first costume ("1P"), and the battle loads.
  fighter: {
    seconds: 76, shots: [64, 69, 73],
    script: ['14:KEY_Return', `18:${at(0.25, 0.29)}`, '18.5:MOUSE_LEFT', `28:${at(0.15, 0.84)}`, '28.5:MOUSE_LEFT',
      '34:MOUSE_LEFT', '37:MOUSE_LEFT', '40:MOUSE_LEFT', '43:MOUSE_LEFT', `52:${at(0.62, 0.31)}`, '52.5:MOUSE_LEFT',
      '57:MOUSE_LEFT', `60:${at(0.08, 0.3)}`, `60.3:${at(0.081, 0.301)}`, '63.5:MOUSE_LEFT', `66:${at(0.61, 0.33)}`,
      `66.3:${at(0.611, 0.331)}`, '67.5:MOUSE_LEFT', `72:${at(0.98, 0.02)}`],
    expect: [/mouse: menu PartySelFighter \w+ selected 0 items 0:0\.013,0\.193,0\.113,0\.323/,
      /PartySelFighter \w+ click on item 0/, /PartySelFighter \w+ accepts item 0/, /MenuCursorView \w+ click on item 0/,
      /MenuCursorView \w+ accepts item 0/],
  },
};

function runCase(name) {
  const c = CASES[name];
  if (!c) throw new Error(`unknown case ${name}`);
  const started = Date.now();
  const script = c.script.map((s) => (s.split(':').length === 2 ? `${s}:0.1` : s)).join(';');
  const p = spawnSync('powershell', ['-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'run.ps1'),
    '-Seconds', String(c.seconds), '-ShotAt', c.shots.join(','), '-QuickStart',
    '-ConfigExtra', `[video]\nwindow_width = ${W}\nwindow_height = ${H}\nwidescreen = true\nforce_aspect = false\n${c.config ?? ''}`], {
    cwd: ROOT, encoding: 'utf8', windowsHide: true,
    env: { ...process.env, OPGA_INPUT_SCRIPT: script, OPGA_PAD_ISOLATE: '', OPGA_PAD_SCRIPT: '', ...(c.env ?? {}) },
  });
  const log = path.join(ROOT, 'build', 'logs', 'run.log');
  if (p.error || !fs.existsSync(log) || fs.statSync(log).mtimeMs < started) {
    throw new Error(`run.ps1 did not produce a new log for ${name} (exit ${p.status})`);
  }
  fs.copyFileSync(log, path.join(OUT, `${name}.log`));
  for (const t of c.shots) {
    const src = path.join(ROOT, 'build', 'logs', `run_${t}.png`);
    if (fs.existsSync(src)) fs.copyFileSync(src, path.join(OUT, `${name}_${t}.png`));
  }
  const lines = fs.readFileSync(log, 'utf8').split(/\r?\n/);
  let from = 0;
  const missing = [];
  for (const re of c.expect) {
    const i = lines.findIndex((l, k) => k >= from && re.test(l));
    if (i < 0) missing.push(String(re));
    else from = i + 1;
  }
  console.log(`${missing.length ? 'FAIL' : 'pass'} ${name}${missing.length ? `: missing ${missing.join(', ')}` : ''}`);
  return missing.length === 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const names = process.argv.slice(2);
  const list = names.includes('all') ? Object.keys(CASES) : names;
  if (!list.length) throw new Error('name a case');
  fs.mkdirSync(OUT, { recursive: true });
  if (fs.existsSync(BACKUP)) throw new Error(`${BACKUP} exists: restore or remove it first`);
  const hadCard = fs.existsSync(USA);
  if (hadCard) fs.renameSync(USA, BACKUP);
  let ok = true;
  try {
    for (const name of list) {
      fs.rmSync(USA, { recursive: true, force: true });
      if (hadCard) fs.cpSync(BACKUP, USA, { recursive: true });
      ok = runCase(name) && ok;
    }
  } finally {
    fs.rmSync(USA, { recursive: true, force: true });
    if (hadCard) fs.renameSync(BACKUP, USA);
  }
  process.exit(ok ? 0 : 1);
}
