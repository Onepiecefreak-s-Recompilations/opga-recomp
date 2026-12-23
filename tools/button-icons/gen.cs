#:package System.Drawing.Common@9.0.0
#:property TargetFramework=net11.0
#:property NoWarn=CA1416
// Draws the button icons of the recompilation: every key of a QWERTY / QWERTZ keyboard, the mouse, and the Xbox,
// PlayStation, GameCube, Switch and Steam controllers.
//   dotnet run gen.cs -- ../../runtime/assets/button_icons [<preview folder>]     (from tools/button-icons, on Windows)
// Writes icons.png (one sheet of 48x48 cells) and icons.tsv (one line per icon: name, cell of the icon, cell of its
// mask). The mask is the symbol alone in white: the game pulses a one-colour shape over the Secret Attack clash icons.
// The style is the game's own button art, as in the first keyboard prompts (programs/ButtonPrompts): hard pixels, a black
// outline with a fringe in steps, a few colours in steps lit from the top left, white letters with a black outline. The
// game's glyphs are 24x24; the grid here is twice as fine, so that words such as SHIFT stay readable.
// A third cell holds the cutout: the outline of the button as a smooth white shape. The runtime draws the coloured ring
// of the Secret Attack wheel around it. Icons with the same outline share one cutout.
// Everything is drawn here; nothing comes from the game or from a controller maker's artwork. Letters: Roboto Bold
// (Apache License 2.0). Names follow SDL, so the runtime can look them up (runtime/src/button_prompts.cpp):
//   Char <code point>      a key that types this character (upper case), whatever its place on the keyboard
//   Key <scancode name>    any other key
//   Mouse Left, Wheel Up ...
//   <family> <SDL button or axis>   families: xbox, xbox360, ps3, ps4, ps5, ps, gc, switch, switch2, switchpair,
//                          switchleft, switchright, switchmini (both single Joy-Cons), steam1, steam2, pad (shared)
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Text;

const int Cell = 48, Over = 8, Columns = 32;
const float Scale = 0.70f;   // shapes are given on a 64x64 field and land inside the cell with room for the fringe
var fonts = new PrivateFontCollection();
fonts.AddFontFile("Roboto-Bold.ttf");
var family = fonts.Families[0];
var icons = new List<(string Name, Action<Canvas> Draw, Action<Graphics> Mask)>();
void Add(string name, Action<Canvas> draw, Action<Graphics> mask) => icons.Add((name, draw, mask));

// ---------------------------------------------------------------- tools
Color Rgb(int v) => Color.FromArgb(255, v >> 16, (v >> 8) & 255, v & 255);
GraphicsPath Round(float x, float y, float w, float h, float r) {
    var p = new GraphicsPath(); float d = Math.Min(2 * r, Math.Min(w, h));
    p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90); p.CloseFigure(); return p;
}
GraphicsPath Circle(float cx, float cy, float r) { var p = new GraphicsPath(); p.AddEllipse(cx - r, cy - r, 2 * r, 2 * r); return p; }
GraphicsPath Poly(params float[] xy) {
    var p = new GraphicsPath(); p.AddPolygon(Enumerable.Range(0, xy.Length / 2).Select(i => new PointF(xy[2 * i], xy[2 * i + 1])).ToArray()); return p;
}
GraphicsPath Curve(params float[] xy) {
    var p = new GraphicsPath(); p.AddClosedCurve(Enumerable.Range(0, xy.Length / 2).Select(i => new PointF(xy[2 * i], xy[2 * i + 1])).ToArray(), 0.55f); return p;
}
// Colour ramps, dark to light: grey, green and red are the game's own (its L, A and B glyphs).
Color[] Ramp(string hex) => hex.Split(' ').Select(h => Rgb(Convert.ToInt32(h, 16))).ToArray();
var Gray = Ramp("424242 636363 8C8C8C ADADAD CECECE E7E7E7 FFFFFF"); var Light = Gray[1..]; var Metal = Gray[..5]; var Face = Gray[2..];
var Green = Ramp("184231 00945A 00CE7B 00F79C 42F7C6"); var Red = Ramp("520000 AD0008 EF0008 F72929 DE8C84");
var Blue = Ramp("001852 0039AD 0063EF 298CF7 94BDEF"); var Yellow = Ramp("5A3900 B57300 EFAD00 FFD629 FFEF9C");
var Lime = Ramp("103900 298400 42BD10 73E742 BDF79C"); var Violet = Ramp("180852 3921AD 5A42E7 8473FF BDB5FF"); var Dark = Ramp("101018 212129 31313A 4A4A52 7B7B84");
void Shade(Canvas g, GraphicsPath p, Color[] ramp) { var m = g.Mask(p); g.Fill(m, ramp, m); }
void Paint(Canvas g, GraphicsPath p, Color c) => g.Fill(g.Mask(p), c);
// Body: the outline with its fringe, filled with the ramp.
void Body(Canvas g, GraphicsPath p, Color[] ramp) {
    g.Shape ??= (GraphicsPath)p.Clone();
    var m = g.Mask(p); g.Outline(m, 4.3f, 0x92); g.Outline(m, 3.2f, 0xB6); g.Outline(m, 2.3f, 255); g.Fill(m, ramp, m);
}
// The line along a path, as a shape.
GraphicsPath Stroke(GraphicsPath p, float w) { var q = (GraphicsPath)p.Clone(); using var pen = new Pen(Color.Black, w) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round }; q.Widen(pen); q.FillMode = FillMode.Winding; return q; }
GraphicsPath Segments(params float[][] lines) { var p = new GraphicsPath(); foreach (var l in lines) { p.StartFigure(); p.AddLines(Enumerable.Range(0, l.Length / 2).Select(i => new PointF(l[2 * i], l[2 * i + 1])).ToArray()); } return p; }
void Line(Graphics g, GraphicsPath p, Color c, float w) { using var pen = new Pen(c, w) { LineJoin = LineJoin.Round }; g.DrawPath(pen, p); }
// Text scaled to fit a box (never larger than maxHeight capitals).
GraphicsPath Text(string s, RectangleF box, float maxCap = 100) {
    var p = new GraphicsPath(FillMode.Winding);                             // the font's outlines overlap
    p.AddString(s, family, (int)FontStyle.Bold, 100, new PointF(0, 0), StringFormat.GenericTypographic);
    var b = p.GetBounds();
    using var capPath = new GraphicsPath(); capPath.AddString("H", family, (int)FontStyle.Bold, 100, new PointF(0, 0), StringFormat.GenericTypographic);
    float cap = capPath.GetBounds().Height, scale = Math.Min(Math.Min(box.Width / Math.Max(b.Width, 1), box.Height / Math.Max(b.Height, 1)), maxCap / cap);
    var m = new Matrix(); m.Translate(box.X + box.Width / 2, box.Y + box.Height / 2); m.Scale(scale, scale); m.Translate(-(b.X + b.Width / 2), -(b.Y + b.Height / 2));
    // Characters that hang at the top or bottom keep their place, so , and ' stay apart.
    if (s.Length == 1 && b.Height < cap * 0.6f && ",.'´`^¨~_-\"˚".Contains(s[0])) {
        var c = capPath.GetBounds(); m = new Matrix(); scale = Math.Min(box.Height / c.Height, maxCap / cap) * 1.15f;
        m.Translate(box.X + box.Width / 2, box.Y + box.Height / 2); m.Scale(scale, scale); m.Translate(-(b.X + b.Width / 2), -(c.Y + c.Height / 2));
    }
    p.Transform(m); return p;
}
// A letter or symbol: black outline, white with a light grey foot. Small ones get a thinner outline.
void Letter(Canvas g, GraphicsPath p, Color? colour = null, bool small = false) {
    var m = g.Mask(p); g.Outline(m, small ? 1.5f : 2.3f, 255); g.Fill(m, colour ?? Color.White);
    if (colour == null && !small) g.Foot(m, Gray[5]);
}
void Fill(Graphics g, GraphicsPath p) => g.FillPath(Brushes.White, p);
Action<Graphics> TextMask(params string[] rows) => g => {
    float h = 52f / rows.Length;
    for (int i = 0; i < rows.Length; i++) Fill(g, Text(rows[i], new RectangleF(5, 6 + i * h + (rows.Length > 1 ? 2 : 0), 54, h - (rows.Length > 1 ? 4 : 0)), 40));
};
GraphicsPath Arrow(string dir, float cx, float cy, float s) {
    var p = new GraphicsPath();
    p.AddPolygon(new PointF[] { new(0, -s), new(s, 0), new(s * 0.38f, 0), new(s * 0.38f, s), new(-s * 0.38f, s), new(-s * 0.38f, 0), new(-s, 0) });
    var m = new Matrix(); m.Translate(cx, cy); m.Rotate(dir switch { "right" => 90, "down" => 180, "left" => 270, _ => 0 }); p.Transform(m); return p;
}
GraphicsPath Tri(string dir, float cx, float cy, float s) {
    var p = Poly(0, -s * 0.8f, s, s * 0.7f, -s, s * 0.7f);
    var m = new Matrix(); m.Translate(cx, cy); m.Rotate(dir switch { "right" => 90, "down" => 180, "left" => 270, _ => 0 }); p.Transform(m); return p;
}

// ---------------------------------------------------------------- keyboard
// Words are too small for an outline: plain dark letters on a flat light face, as SPACE and W A S D had in the first set,
// or plain white ones on a dark button.
void Word(Canvas g, GraphicsPath p, bool dark = true) => Paint(g, p, dark ? Color.Black : Color.White);
// Keycap: dark skirt, lighter on the left, a grey rim around the lit face.
void Cap(Canvas g, float w = 54, bool word = false) {
    var cap = Round(5, 5, w, 54, 11); Body(g, cap, Gray); var m = g.Mask(cap);
    g.Fill(m, Gray[2]); g.Fill(g.Where(m, (x, y) => x >= g.W / 2), Gray[1]); g.Fill(g.Where(m, (x, y) => y >= 35), Gray[0]);
    Paint(g, Round(10, 7.5f, w - 10, 41, 8), Gray[1]);
    if (!word) { Shade(g, Round(13, 10.5f, w - 16, 35, 6), Face); return; }
    var face = g.Mask(Round(11, 8.5f, w - 12, 39, 7)); g.Fill(face, Gray[6]); g.Fill(g.Where(face, (x, y) => y >= 31), Gray[4]);
}
void KeyText(string name, params string[] rows) => Add(name, g => {
    bool word = rows.Length > 1 || rows[0].Length > 3 || rows[0] == "<>"; Cap(g, 54, word);
    if (!word && rows[0].Length == 1) Letter(g, Text(rows[0], new RectangleF(14, 11, 36, 34), 25));
    else if (!word) Letter(g, Text(rows[0], new RectangleF(11, 13, 42, 30), 18), null, true);
    else if (rows.Length == 1) Word(g, Text(rows[0], new RectangleF(12.5f, 13, 39, 30), 20));
    else { Word(g, Text(rows[0], new RectangleF(12.5f, 11, 39, 15), 13)); Word(g, Text(rows[1], new RectangleF(12.5f, 29, 39, 15), 13)); }
}, TextMask(rows));
void KeyShape(string name, Func<float, float, float, GraphicsPath> shape) =>
    Add(name, g => { Cap(g); Letter(g, shape(32, 28, 13)); }, g => Fill(g, shape(32, 32, 24)));

var chars = new SortedSet<int>();
for (int c = 0x21; c < 0x7F; c++) if (c is < 'a' or > 'z') chars.Add(c);
for (int c = 0xA1; c <= 0xFF; c++) if (c is not (0xAD or >= 0xE0 and <= 0xFE and not 0xF7)) chars.Add(c);     // Latin-1
foreach (var c in "ĂĄĆČĎĐĘĚĞĢĪĮİĶĹĻĽŁŃŅŇŐŒŔŘŚŞŠŢŤŪŮŰŲŹŻŽȘȚẞ€˚ˇ˘˙˛˝„”’«»№") chars.Add(c);                           // Central European, Turkish, Baltic
foreach (int c in chars) KeyText($"Char {c:X4}", char.ConvertFromUtf32(c));

KeyText("Key Escape", "ESC"); KeyText("Key Tab", "TAB"); KeyText("Key CapsLock", "CAPS"); KeyText("Key Space", "SPACE");
KeyText("Key Backspace", "BACK", "SPACE"); KeyText("Key Insert", "INS"); KeyText("Key Delete", "DEL"); KeyText("Key Home", "HOME"); KeyText("Key End", "END");
KeyText("Key PageUp", "PAGE", "UP"); KeyText("Key PageDown", "PAGE", "DOWN"); KeyText("Key PrintScreen", "PRINT"); KeyText("Key ScrollLock", "SCR", "LOCK"); KeyText("Key Pause", "PAUSE");
KeyText("Key Left Shift", "SHIFT", "L"); KeyText("Key Right Shift", "SHIFT", "R"); KeyText("Key Left Ctrl", "CTRL", "L"); KeyText("Key Right Ctrl", "CTRL", "R");
KeyText("Key Left Alt", "ALT", "L"); KeyText("Key Right Alt", "ALT", "R"); KeyText("Key Left GUI", "GUI", "L"); KeyText("Key Right GUI", "GUI", "R");
// SDL names these three after the platform.
KeyText("Key Left Windows", "WIN", "L"); KeyText("Key Right Windows", "WIN", "R"); KeyText("Key Left Command", "CMD", "L"); KeyText("Key Right Command", "CMD", "R");
KeyText("Key Left Option", "OPT", "L"); KeyText("Key Right Option", "OPT", "R");
KeyText("Key Application", "MENU"); KeyText("Key Menu", "MENU"); KeyText("Key NonUSBackslash", "<>"); KeyText("Key Numlock", "NUM", "LOCK");
KeyText("Key Mute", "MUTE"); KeyText("Key VolumeUp", "VOL", "+"); KeyText("Key VolumeDown", "VOL", "-");
KeyText("Key MediaPlay", "PLAY"); KeyText("Key MediaPlayPause", "PLAY"); KeyText("Key MediaPause", "PAUSE"); KeyText("Key MediaStop", "STOP"); KeyText("Key MediaNextTrack", "NEXT"); KeyText("Key MediaPreviousTrack", "PREV");
for (int i = 1; i <= 24; i++) KeyText($"Key F{i}", $"F{i}");
for (int i = 0; i <= 9; i++) KeyText($"Key Keypad {i}", "NUM", $"{i}");
foreach (var k in new[] { "/", "*", "-", "+", ".", "=", "," }) KeyText($"Key Keypad {k}", "NUM", k);
KeyText("Key Keypad Enter", "NUM", "ENTER");
KeyText("Key", "KEY");                                                     // any key without an icon of its own
// The space bar for wide places: a 112x64 picture squeezed into the cell (kWideKey in button_prompts.cpp).
Add("Key Space wide", g => {
    g.Widen(84); Cap(g, 104, true); Word(g, Text("SPACE", new RectangleF(16, 13, 82, 30), 24));
}, TextMask("SPACE"));
foreach (var d in new[] { "Up", "Down", "Left", "Right" }) KeyShape($"Key {d}", (x, y, s) => Arrow(d.ToLower(), x, y, s));
KeyShape("Key Return", (x, y, s) => { var p = Poly(s, -s, s, s * 0.45f, -s * 0.25f, s * 0.45f, -s * 0.25f, s * 0.95f, -s, s * 0.15f, -s * 0.25f, -s * 0.65f, -s * 0.25f, -s * 0.15f, s * 0.42f, -s * 0.15f, s * 0.42f, -s); var m = new Matrix(); m.Translate(x, y); p.Transform(m); return p; });

// ---------------------------------------------------------------- mouse
void MouseBody(Canvas g, string part) {
    var body = Round(10.5f, 5, 43, 55, 21); Body(g, body, Light); var m = g.Mask(body); int mid = Cell / 2;
    if (part is "Left" or "Right") { var half = g.Where(m, (x, y) => y < 21 && (part == "Left" ? x < mid : x >= mid)); g.Fill(half, part == "Left" ? Green : Red, half); }
    g.Fill(g.Where(m, (x, y) => y is 21 or 22 || (y < 21 && (x == mid - 1 || x == mid))), Color.Black);
    var wheel = g.Mask(Round(28.6f, 11, 6.8f, 13, 3)); g.Outline(wheel, 1.5f, 255);
    if (part is "Middle" or "Wheel") g.Fill(wheel, Green[3]); else g.Fill(wheel, Gray[3]);
}
void MouseMask(Graphics g, string part) {
    var body = Round(13, 3, 38, 58, 19); Line(g, body, Color.White, 5);
    using var pen = new Pen(Color.White, 4); g.DrawLine(pen, 13, 29, 51, 29);
    var state = g.Save(); g.SetClip(body);
    if (part == "Left") g.FillRectangle(Brushes.White, 10, 0, 21, 29);
    if (part == "Right") g.FillRectangle(Brushes.White, 33, 0, 21, 29);
    if (part is "Middle" or "Wheel") Fill(g, Round(27, 8, 10, 17, 5));
    g.Restore(state);
}
foreach (var b in new[] { "Left", "Middle", "Right" }) Add($"Mouse {b}", g => MouseBody(g, b), g => MouseMask(g, b));
foreach (var n in new[] { 1, 2 }) Add($"Mouse Side {n}", g => { MouseBody(g, ""); Letter(g, Text($"M{n + 3}", new RectangleF(15, 34, 34, 19), 15), null, true); },
    g => { MouseMask(g, ""); Fill(g, Text($"M{n + 3}", new RectangleF(18, 34, 28, 18), 17)); });
foreach (var d in new[] { "Up", "Down", "Left", "Right" }) {
    Add($"Wheel {d}", g => { MouseBody(g, "Wheel"); Letter(g, Tri(d.ToLower(), 32, 44, 8)); }, g => { MouseMask(g, "Wheel"); Fill(g, Tri(d.ToLower(), 32, 43, 9)); });
}

// ---------------------------------------------------------------- controllers
void Disc(string name, string text, Color[] ramp, Color? letter = null) => Add(name, g => {
    Body(g, Circle(32, 32, 27), ramp); Letter(g, Text(text, new RectangleF(16, 15, 32, 34), 28), letter);
}, TextMask(text));
void Symbol(string name, string shape, int colour) {
    GraphicsPath Make(float r) => shape switch {
        "cross" => Segments(new[] { 32 - r * 0.85f, 32 - r * 0.85f, 32 + r * 0.85f, 32 + r * 0.85f }, new[] { 32 + r * 0.85f, 32 - r * 0.85f, 32 - r * 0.85f, 32 + r * 0.85f }),
        "circle" => Circle(32, 32, r), "square" => Round(32 - r * 0.88f, 32 - r * 0.88f, r * 1.76f, r * 1.76f, 1.5f), _ => Poly(32, 32 - r * 1.1f, 32 + r * 1.05f, 32 + r * 0.72f, 32 - r * 1.05f, 32 + r * 0.72f) };
    Add(name, g => { Body(g, Circle(32, 32, 27), Dark); Letter(g, Stroke(Make(13), 5.5f), Rgb(colour)); }, g => Fill(g, Stroke(Make(20), 8)));
}
void Plate(string name, Func<GraphicsPath> shape, RectangleF box, string text, Color[]? ramp = null, float cap = 20) => Add(name, g => {
    Body(g, shape(), ramp ?? Light); if (cap < 16) Word(g, Text(text, box, cap), false); else Letter(g, Text(text, box, cap), null, text.Length > 2);
}, TextMask(text));
GraphicsPath Bumper(bool left) => left ? Curve(6, 44, 9, 25, 24, 17, 50, 17, 58, 24, 58, 40, 50, 46, 24, 46) : Curve(58, 44, 55, 25, 40, 17, 14, 17, 6, 24, 6, 40, 14, 46, 40, 46);
GraphicsPath Trigger(bool left) => left ? Curve(14, 54, 12, 30, 22, 9, 40, 7, 50, 14, 52, 36, 48, 54, 32, 58) : Curve(50, 54, 52, 30, 42, 9, 24, 7, 14, 14, 12, 36, 16, 54, 32, 58);
void Shoulders(string fam, string lb, string rb, string lt, string rt) {
    Plate($"{fam} leftshoulder", () => Bumper(true), new(13, 21, 40, 22), lb); Plate($"{fam} rightshoulder", () => Bumper(false), new(11, 21, 40, 22), rb);
    Plate($"{fam} lefttrigger", () => Trigger(true), new(16, 18, 32, 28), lt); Plate($"{fam} righttrigger", () => Trigger(false), new(16, 18, 32, 28), rt);
}
void Pill(string name, string text) => Plate(name, () => Round(4, 19, 56, 26, 13), new(9, 23, 46, 18), text, Dark, 13);
void Round3(string name, GraphicsPath symbol) => Add(name, g => { Body(g, Circle(32, 32, 24), Metal); Letter(g, symbol, null, true); },
    g => { g.TranslateTransform(32, 32); g.ScaleTransform(1.9f, 1.9f); g.TranslateTransform(-32, -32); Fill(g, symbol); });
var Bars = Stroke(Segments(new[] { 23f, 25, 41, 25 }, new[] { 23f, 32, 41, 32 }, new[] { 23f, 39, 41, 39 }), 3.4f);
var Views = Stroke(Segments(new[] { 22f, 23, 35, 23, 35, 34, 22, 34, 22, 23 }, new[] { 39f, 29, 42, 29, 42, 41, 28, 41, 28, 38 }), 2.8f);
var Share = Stroke(Segments(new[] { 24f, 34, 24, 42, 40, 42, 40, 34 }, new[] { 32f, 37, 32, 23 }, new[] { 27f, 27, 32, 22, 37, 27 }), 3);

// sticks: the whole stick, one direction, and the stick pressed in
void Sticks(string fam, string side, string letter, Color[] ramp) {
    void Stick(Canvas g, string? dir, bool press) {
        Body(g, Circle(32, 32, 27), Dark);
        float dx = dir == "left" ? -5 : dir == "right" ? 5 : 0, dy = dir == "up" ? -5 : dir == "down" ? 5 : 0;
        var top = g.Mask(Circle(32 + dx, 32 + dy, dir == null ? 18 : 15)); g.Outline(top, 1.5f, 255); g.Fill(top, ramp, top);
        if (press) Letter(g, Tri("down", 32, 12, 7), null, true);
        if (letter != "") Letter(g, Text(letter, new RectangleF(20 + dx, 21 + dy, 24, 22), 18));
        if (dir != null) Letter(g, Tri(dir, 32 + dx * 4.6f, 32 + dy * 4.6f, 7), null, true);
    }
    void StickMask(Graphics g, string? dir) {
        if (dir == null) { Line(g, Circle(32, 32, 26), Color.White, 5); Fill(g, Text(letter, new RectangleF(17, 17, 30, 30), 27)); }
        else Fill(g, Arrow(dir, 32, 32, 25));
    }
    Add($"{fam} {side}stick*", g => Stick(g, null, false), g => StickMask(g, null));
    Add($"{fam} {side}stick", g => Stick(g, null, true), g => StickMask(g, null));
    foreach (var (axis, dir) in new[] { ("x-", "left"), ("x+", "right"), ("y-", "up"), ("y+", "down") }) Add($"{fam} {side}{axis}", g => Stick(g, dir, false), g => StickMask(g, dir));
}
Sticks("pad", "left", "L", Light); Sticks("pad", "right", "R", Light);
Sticks("gc", "left", "", Light); Sticks("gc", "right", "C", Yellow);

GraphicsPath PlusShape(float a, float w) => Poly(32 - w, 32 - a, 32 + w, 32 - a, 32 + w, 32 - w, 32 + a, 32 - w, 32 + a, 32 + w, 32 + w, 32 + w, 32 + w, 32 + a, 32 - w, 32 + a, 32 - w, 32 + w, 32 - a, 32 + w, 32 - a, 32 - w, 32 - w, 32 - w);
foreach (var dir in new[] { "up", "down", "left", "right" }) Add($"pad dp{dir}", g => {
    var plus = PlusShape(27, 10); Body(g, plus, Light);
    float dx = dir == "left" ? -1 : dir == "right" ? 1 : 0, dy = dir == "up" ? -1 : dir == "down" ? 1 : 0;
    var m = g.Mask(plus); var arm = g.Where(m, (x, y) => (dx != 0 ? (x - 23.5f) * dx : (y - 23.5f) * dy) > 7); g.Fill(arm, Green, arm);
    Letter(g, Tri(dir, 32 + dx * 19, 32 + dy * 19, 5.5f), null, true);
}, g => Fill(g, Arrow(dir, 32, 32, 25)));

Disc("xbox a", "A", Lime); Disc("xbox b", "B", Red); Disc("xbox x", "X", Blue); Disc("xbox y", "Y", Yellow);
Shoulders("xbox", "LB", "RB", "LT", "RT"); Round3("xbox back", Views); Round3("xbox start", Bars); Round3("xbox misc1", Share);
Pill("xbox360 back", "BACK"); Pill("xbox360 start", "START"); Pill("xbox guide", "GUIDE");

Symbol("ps a", "cross", 0x298CF7); Symbol("ps b", "circle", 0xF72929); Symbol("ps x", "square", 0xF77BC6); Symbol("ps y", "triangle", 0x00F79C);
Shoulders("ps", "L1", "R1", "L2", "R2");
Pill("ps3 back", "SELECT"); Pill("ps3 start", "START"); Pill("ps4 back", "SHARE"); Pill("ps4 start", "OPTIONS"); Pill("ps5 back", "CREATE"); Pill("ps5 start", "OPTIONS");
Pill("ps guide", "HOME"); Pill("ps misc1", "MUTE");
Plate("ps touchpad", () => Round(5, 14, 54, 36, 8), new(10, 19, 44, 26), "TOUCH", Dark, 13);

// SDL names a button by its place: east ("b") is X on a GameCube controller and west ("x") is B.
Disc("gc a", "A", Green); Disc("gc x", "B", Red);
GraphicsPath Kidney(bool upright) { var p = Curve(17, 47, 12, 32, 17, 17, 30, 8, 45, 9, 51, 19, 45, 29, 39, 37, 37, 49, 28, 56); if (!upright) { var m = new Matrix(); m.RotateAt(68, new PointF(32, 32)); p.Transform(m); } return p; }
Plate("gc b", () => Kidney(true), new(17, 17, 22, 26), "X", null, 20); Plate("gc y", () => Kidney(false), new(21, 17, 24, 24), "Y", null, 20);
Plate("gc rightshoulder", () => Round(5, 17, 54, 30, 9), new(14, 21, 36, 22), "Z", Violet);
Plate("gc back", () => Round(5, 17, 54, 30, 9), new(14, 21, 36, 22), "Z", Violet);   // the NSO GameCube controller's Z
Plate("gc lefttrigger", () => Trigger(true), new(16, 18, 32, 28), "L"); Plate("gc righttrigger", () => Trigger(false), new(16, 18, 32, 28), "R");
Pill("gc start", "START"); Pill("gc guide", "HOME");

foreach (var (n, t) in new[] { ("a", "B"), ("b", "A"), ("x", "Y"), ("y", "X") }) Disc($"switch {n}", t, Dark);
Shoulders("switch", "L", "R", "ZL", "ZR"); Disc("switch back", "-", Dark); Disc("switch start", "+", Dark);
var House = Poly(32, 19, 46, 32, 41, 32, 41, 44, 35, 44, 35, 36, 29, 36, 29, 44, 23, 44, 23, 32, 18, 32);
Round3("switch guide", House);
void SmallSquare(string name, GraphicsPath symbol, Action<Graphics> mask) => Add(name, g => { Body(g, Round(8, 8, 48, 48, 10), Dark); Letter(g, symbol); }, mask);
foreach (var n in new[] { "switch misc1", "switchleft guide" }) SmallSquare(n, Circle(32, 32, 11), g => { Line(g, Round(9, 9, 46, 46, 10), Color.White, 5); Fill(g, Circle(32, 32, 12)); });
SmallSquare("switch misc2", Text("C", new(18, 18, 28, 28), 26), TextMask("C"));
void Paddle(string name, string text) => Plate(name, () => Round(16, 5, 32, 54, 13), new(18, 20, 28, 24), text, null, 17);
Paddle("switch2 paddle1", "GR"); Paddle("switch2 paddle2", "GL");
// The rail buttons of a pair, by Joy-Con and name.
void Rail(string name, params string[] rows) => Add(name, g => {
    Body(g, Round(4, 19, 56, 26, 13), Dark);
    Word(g, Text(string.Join(" ", rows), new RectangleF(9, 23, 46, 18), 14), false);
}, TextMask(rows));
Rail("switchpair paddle1", "R", "SR"); Rail("switchpair paddle2", "L", "SL"); Rail("switchpair paddle3", "R", "SL"); Rail("switchpair paddle4", "L", "SR");
// One Joy-Con, held sideways: the pictures are upright for the player.
Rail("switchmini leftshoulder", "SL"); Rail("switchmini rightshoulder", "SR");
Sticks("switchmini", "left", "", Light);
foreach (var (n, d) in new[] { ("a", "down"), ("b", "right"), ("x", "left"), ("y", "up") })
    Add($"switchleft {n}", g => { Body(g, Circle(32, 32, 27), Dark); Letter(g, Tri(d, 32, 32, 12)); }, g => Fill(g, Tri(d, 32, 32, 25)));
Disc("switchleft start", "-", Dark);
Plate("switchleft paddle2", () => Bumper(true), new(13, 21, 40, 22), "L"); Plate("switchleft paddle4", () => Trigger(true), new(16, 18, 32, 28), "ZL");
foreach (var (n, t) in new[] { ("a", "A"), ("b", "X"), ("x", "B"), ("y", "Y") }) Disc($"switchright {n}", t, Dark);
Plate("switchright paddle1", () => Bumper(false), new(11, 21, 40, 22), "R"); Plate("switchright paddle3", () => Trigger(false), new(16, 18, 32, 28), "ZR");

// Steam. steam1: the first Steam Controller (2015), coloured letters, round trackpads for the D-pad and the right stick.
// steam2: the second one and the Steam Deck, white letters, square trackpads. The Steam button is a word, not the logo.
foreach (var (n, t, c) in new[] { ("a", "A", 0x73E742), ("b", "B", 0xF72929), ("x", "X", 0x298CF7), ("y", "Y", 0xFFD629) }) {
    Disc($"steam1 {n}", t, Dark, Rgb(c)); Disc($"steam2 {n}", t, Dark);
}
Shoulders("steam1", "LB", "RB", "LT", "RT"); Shoulders("steam2", "L1", "R1", "L2", "R2");
Pill("steam1 guide", "STEAM"); Pill("steam2 guide", "STEAM");
Round3("steam1 back", Tri("left", 31, 32, 9)); Round3("steam1 start", Tri("right", 33, 32, 9));
Round3("steam2 back", Views); Round3("steam2 start", Bars);
void Dots(Graphics g, float step, float r) { foreach (var i in new[] { -1, 0, 1 }) Fill(g, Circle(32 + i * step, 32, r)); }
Add("steam2 misc1", g => { Body(g, Round(4, 19, 56, 26, 13), Dark); foreach (var i in new[] { -1, 0, 1 }) Word(g, Circle(32 + i * 13, 32, 4), false); }, g => Dots(g, 19, 7.5f));
Paddle("steam1 paddle1", "RG"); Paddle("steam1 paddle2", "LG");
Paddle("steam2 paddle1", "R4"); Paddle("steam2 paddle2", "L4"); Paddle("steam2 paddle3", "R5"); Paddle("steam2 paddle4", "L5");
foreach (var (n, t) in new[] { ("touchpad", "L"), ("misc2", "R") }) Add($"steam2 {n}", g => {
    Body(g, Round(5, 5, 54, 54, 7), Dark); Paint(g, Stroke(Round(11, 11, 42, 42, 4), 1.6f), Dark[4]);
    Letter(g, Text(t, new RectangleF(20, 26, 24, 24), 20)); Letter(g, Tri("down", 32, 18, 6), null, true);
}, g => { Line(g, Round(7, 7, 50, 50, 7), Color.White, 5); Fill(g, Text(t, new RectangleF(17, 17, 30, 30), 27)); });
void RoundPad(Canvas g) { Body(g, Circle(32, 32, 27), Dark); Paint(g, Stroke(Circle(32, 32, 22), 1.6f), Dark[4]); }
void RoundPadMask(Graphics g) { Line(g, Circle(32, 32, 26), Color.White, 5); Fill(g, Text("R", new RectangleF(17, 17, 30, 30), 27)); }
Add("steam1 rightstick*", g => { RoundPad(g); Letter(g, Text("R", new RectangleF(20, 20, 24, 24), 22)); }, RoundPadMask);
Add("steam1 rightstick", g => { RoundPad(g); Letter(g, Text("R", new RectangleF(20, 26, 24, 22), 18)); Letter(g, Tri("down", 32, 17, 6), null, true); }, RoundPadMask);
foreach (var (dir, axis, dx, dy) in new[] { ("left", "x-", -1, 0), ("right", "x+", 1, 0), ("up", "y-", 0, -1), ("down", "y+", 0, 1) }) {
    Add($"steam1 right{axis}", g => { RoundPad(g); Letter(g, Text("R", new RectangleF(21 - dx * 5, 21 - dy * 6, 22, 22), 17)); Letter(g, Tri(dir, 32 + dx * 18, 32 + dy * 18, 6), null, true); }, g => Fill(g, Arrow(dir, 32, 32, 25)));
    Add($"steam1 dp{dir}", g => {
        RoundPad(g); var cross = g.Mask(PlusShape(18, 6.5f)); g.Outline(cross, 1.5f, 255); g.Fill(cross, Light, cross);
        Letter(g, Tri(dir, 32 + dx * 16, 32 + dy * 16, 7), null, true);
    }, g => Fill(g, Arrow(dir, 32, 32, 25)));
}

// SDL's paddle1 to paddle4 are right upper, left upper, right lower, left lower; the labels are the Xbox Elite's.
foreach (var (n, t) in new[] { ("paddle1", "P1"), ("paddle2", "P3"), ("paddle3", "P2"), ("paddle4", "P4") }) Paddle($"pad {n}", t);
Paddle("ps5 paddle1", "RB"); Paddle("ps5 paddle2", "LB"); Pill("ps5 paddle3", "R FN"); Pill("ps5 paddle4", "L FN");   // DualSense Edge
for (int i = 1; i <= 6; i++) Pill($"pad misc{i}", $"MISC{i}");
Plate("pad touchpad", () => Round(5, 14, 54, 36, 8), new(10, 19, 44, 26), "TOUCH", Dark, 13);
Pill("none", "NONE");

// ---------------------------------------------------------------- sheet
var outDir = args[0]; Directory.CreateDirectory(outDir);
var names = new HashSet<string>(); foreach (var i in icons) if (!names.Add(i.Name)) throw new Exception($"{i.Name} is drawn twice");
int cells = icons.Count * 2 + 32, rows2 = (cells + Columns - 1) / Columns;
using var sheet = new Bitmap(Columns * Cell, rows2 * Cell, PixelFormat.Format32bppArgb);
// The one-colour masks stay smooth, as the game's pulsing letters are.
Bitmap RenderMask(Action<Graphics> draw) {
    using var big = new Bitmap(Cell * Over, Cell * Over, PixelFormat.Format32bppPArgb);
    using (var g = Graphics.FromImage(big)) { g.SmoothingMode = SmoothingMode.AntiAlias; g.PixelOffsetMode = PixelOffsetMode.HighQuality; g.ScaleTransform(Over * Cell / 64f, Over * Cell / 64f); draw(g); }
    return Shrink(big, Over, Over);
}
// The button's outline with its black line, smooth: the ring around it must not show the icon's pixels.
Bitmap RenderCutout(Action<Canvas> draw) {
    var c = new Canvas(Cell, Cell, Scale); draw(c);
    using var big = new Bitmap(Cell * Over, Cell * Over, PixelFormat.Format32bppPArgb);
    using (var g = Graphics.FromImage(big)) {
        g.SmoothingMode = SmoothingMode.AntiAlias; g.PixelOffsetMode = PixelOffsetMode.HighQuality;
        float edge = (Cell - 64 * Scale) / 2; g.ScaleTransform(Over * (float)Cell / c.W, Over); g.TranslateTransform(edge, edge); g.ScaleTransform(Scale, Scale);
        g.FillPath(Brushes.White, c.Shape!); Line(g, c.Shape!, Color.White, 2 * 2.3f / Scale);
    }
    return Shrink(big, Over, Over);
}
Bitmap Render(Action<Canvas> draw) {
    var c = new Canvas(Cell, Cell, Scale); draw(c); using var b = c.ToBitmap();
    if (c.W == Cell) return new Bitmap(b);
    // A wide picture is squeezed into its cell; the runtime draws it wide again.
    int k = c.W / 12; using var big = new Bitmap(Cell * k, Cell, PixelFormat.Format32bppArgb);
    for (int y = 0; y < Cell; y++) for (int x = 0; x < big.Width; x++) big.SetPixel(x, y, b.GetPixel(x * c.W / big.Width, y));
    return Shrink(big, k, 1);
}
Bitmap Shrink(Bitmap big, int kx, int ky) {
    var small = new Bitmap(big.Width / kx, big.Height / ky, PixelFormat.Format32bppArgb);
    var data = big.LockBits(new Rectangle(0, 0, big.Width, big.Height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
    var src = new byte[data.Stride * big.Height]; System.Runtime.InteropServices.Marshal.Copy(data.Scan0, src, 0, src.Length); big.UnlockBits(data);
    for (int y = 0; y < small.Height; y++) for (int x = 0; x < small.Width; x++) {
        int a = 0, r = 0, gr = 0, b = 0;
        for (int j = 0; j < ky; j++) for (int i = 0; i < kx; i++) { int o = (y * ky + j) * data.Stride + (x * kx + i) * 4, al = src[o + 3]; a += al; r += src[o + 2] * al; gr += src[o + 1] * al; b += src[o] * al; }
        if (a > 0) small.SetPixel(x, y, Color.FromArgb(a / (kx * ky), r / a, gr / a, b / a));
    }
    return small;
}
var tsv = new StringBuilder("# name\ticon cell\tmask cell\tcutout cell (cells of 48x48, 32 per row; written by tools/button-icons/gen.cs)\n");
int next = 0;
using var sheetG = Graphics.FromImage(sheet); sheetG.CompositingMode = CompositingMode.SourceCopy;
void Put(Bitmap b, int cell) => sheetG.DrawImageUnscaled(b, cell % Columns * Cell, cell / Columns * Cell);
var rendered = icons.Select(i => (i.Name, Icon: Render(i.Draw), Mask: RenderMask(i.Mask), Cutout: RenderCutout(i.Draw))).ToList();
string Pixels(Bitmap b) { var t = new StringBuilder(); for (int y = 0; y < Cell; y++) for (int x = 0; x < Cell; x++) t.Append((char)b.GetPixel(x, y).A); return t.ToString(); }
var cutouts = new Dictionary<string, (int Cell, string First, int Count)>();
foreach (var (name, icon, mask, cutout) in rendered) {
    Put(icon, next); Put(mask, next + 1);
    var key = Pixels(cutout);
    if (!cutouts.TryGetValue(key, out var shape)) { shape = (cells - 1 - cutouts.Count, name, 0); Put(cutout, shape.Cell); }
    cutouts[key] = shape with { Count = shape.Count + 1 };
    tsv.Append(name).Append('\t').Append(next).Append('\t').Append(next + 1).Append('\t').Append(shape.Cell).Append('\n'); next += 2;
}
if (next + cutouts.Count > cells) throw new Exception($"{cutouts.Count} cutouts do not fit");
foreach (var c in cutouts.Values) Console.WriteLine($"cutout {c.Cell}: {c.Count} icons, first {c.First}");
sheet.Save(Path.Combine(outDir, "icons.png"), ImageFormat.Png);
File.WriteAllText(Path.Combine(outDir, "icons.tsv"), tsv.ToString());
Console.WriteLine($"{icons.Count} icons, sheet {sheet.Width}x{sheet.Height}, {new FileInfo(Path.Combine(outDir, "icons.png")).Length / 1024} KB");

// Contact sheets to look at: icons on the game's dark and light backgrounds, with their names; masks beside them.
if (args.Length > 1) {
    Directory.CreateDirectory(args[1]);
    const int PerRow = 16, W = 92, H = 96;
    foreach (var (file, pick) in new (string, Func<string, bool>)[] { ("keys", n => n.StartsWith("Key") || n.StartsWith("Char 00") && Convert.ToInt32(n[5..], 16) < 0x7F || n is "Char 00C4" or "Char 00D6" or "Char 00DC" or "Char 00DF" or "Char 00B4"), ("accents", n => n.StartsWith("Char") ), ("mouse_pads", n => !n.StartsWith("Key") && !n.StartsWith("Char")) }) {
        var list = rendered.Where(r => pick(r.Name)).ToList();
        using var page = new Bitmap(PerRow * W, (list.Count + PerRow - 1) / PerRow * H);
        using var g = Graphics.FromImage(page); g.Clear(Rgb(0x35506A)); g.InterpolationMode = InterpolationMode.NearestNeighbor; g.PixelOffsetMode = PixelOffsetMode.Half; g.TextRenderingHint = TextRenderingHint.AntiAlias;
        using var f = new Font("Segoe UI", 7);
        for (int i = 0; i < list.Count; i++) { int x = i % PerRow * W, y = i / PerRow * H; g.DrawImage(list[i].Icon, x + 2, y + 4, 60, 60); g.DrawImage(list[i].Mask, x + 62, y + 20, 26, 26); g.DrawString(list[i].Name.Replace("Key ", "").Replace("Char ", "U+"), f, Brushes.White, x + 1, y + 68); }
        page.Save(Path.Combine(args[1], file + ".png"), ImageFormat.Png);
    }
}

// A picture made of whole pixels. Shapes come as paths on the 64x64 field and become masks: a pixel is in or out.
class Canvas(int w, int h, float scale) {
    public GraphicsPath? Shape;   // the outline of the button
    Color[,] pixels = new Color[w, h];
    public int W { get; private set; } = w;
    public int H => h;
    public void Widen(int width) { W = width; pixels = new Color[W, H]; }
    // The field's middle line stays in the middle of the cell; a wide picture starts at the same left edge.
    public bool[,] Mask(GraphicsPath path) {
        const int N = 8;
        using var big = new Bitmap(W * N, H * N, PixelFormat.Format32bppPArgb);
        using (var g = Graphics.FromImage(big)) {
            g.PixelOffsetMode = PixelOffsetMode.Half; g.ScaleTransform(N, N); float edge = (H - 64 * scale) / 2; g.TranslateTransform(edge, edge); g.ScaleTransform(scale, scale); g.FillPath(Brushes.White, path);
        }
        var data = big.LockBits(new Rectangle(0, 0, big.Width, big.Height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
        var src = new byte[data.Stride * big.Height]; System.Runtime.InteropServices.Marshal.Copy(data.Scan0, src, 0, src.Length); big.UnlockBits(data);
        var m = new bool[W, H];
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            int n = 0;
            for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) if (src[(y * N + j) * data.Stride + (x * N + i) * 4 + 3] > 127) n++;
            m[x, y] = 2 * n >= N * N;
        }
        return m;
    }
    public bool[,] Where(bool[,] m, Func<int, int, bool> keep) { var r = new bool[W, H]; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) r[x, y] = m[x, y] && keep(x, y); return r; }
    public void Fill(bool[,] m, Color c) { for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (m[x, y]) pixels[x, y] = c; }
    // Light from the top left in steps of the ramp, over the box around `area`.
    public void Fill(bool[,] m, Color[] ramp, bool[,] area) {
        var (x0, y0, x1, y1) = Box(area);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (m[x, y]) {
            double u = (x + 0.5 - x0) / (x1 - x0), v = (y + 0.5 - y0) / (y1 - y0);
            double t = 1 - 0.7 * v - 0.3 * u + 0.35 * Math.Exp(-((u - 0.3) * (u - 0.3) + (v - 0.25) * (v - 0.25)) / 0.02);
            pixels[x, y] = ramp[Math.Clamp((int)(t * ramp.Length), 0, ramp.Length - 1)];
        }
    }
    // Black around a shape; a translucent one only goes where nothing is yet.
    public void Outline(bool[,] m, float width, int alpha) {
        int r = (int)Math.Ceiling(width);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            if (m[x, y] || (alpha < 255 && pixels[x, y].A == 255)) continue;
            bool near = false;
            for (int j = Math.Max(0, y - r); j <= Math.Min(H - 1, y + r) && !near; j++) for (int i = Math.Max(0, x - r); i <= Math.Min(W - 1, x + r); i++) if (m[i, j] && (i - x) * (i - x) + (j - y) * (j - y) <= width * width) { near = true; break; }
            if (near) pixels[x, y] = Color.FromArgb(alpha, 0, 0, 0);
        }
    }
    public void Foot(bool[,] m, Color c) { var (_, y0, _, y1) = Box(m); Fill(Where(m, (x, y) => y >= y0 + (y1 - y0) * 0.6), c); }
    (int, int, int, int) Box(bool[,] m) {
        int x0 = W, y0 = H, x1 = 0, y1 = 0;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (m[x, y]) { x0 = Math.Min(x0, x); y0 = Math.Min(y0, y); x1 = Math.Max(x1, x + 1); y1 = Math.Max(y1, y + 1); }
        return (x0, y0, Math.Max(x1, x0 + 1), Math.Max(y1, y0 + 1));
    }
    public Bitmap ToBitmap() { var b = new Bitmap(W, H, PixelFormat.Format32bppArgb); for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) b.SetPixel(x, y, pixels[x, y]); return b; }
}
