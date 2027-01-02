// GameCube PAD library on aurora's PAD layer (aurora::pad: SDL gamepads plus keyboard bindings). In hle/opga/
// because its new addresses are GOQEAF's own (tools/rebind-runtime.mjs leaves that folder alone).
//
// OPGA reads its controls through PAD. The game's controller poll 80257BFC calls PADRead, PADClampCircle (runs
// translated on the returned array), a four-pad loop, PADReset for channels reporting PAD_ERR_NO_CONTROLLER and
// PADControlMotor; PADInit 80205C2C runs at boot. These replacements route PADInit / PADRead / PADControlMotor /
// PADReset / PADRecalibrate to aurora.
//
// Guest PADStatus (GameCube SDK, 12 bytes, big-endian): button u16 +0x0, stickX s8 +0x2, stickY +0x3, substickX +0x4,
// substickY +0x5, triggerL u8 +0x6, triggerR +0x7, analogA +0x8, analogB +0x9, err s8 +0xA, pad +0xB. aurora's PC
// PADStatus adds an extButton word, so each entry is copied field by field.
//
// Keyboard and mouse: input_mapping.h holds the bindings (F10 > Controls, [keyboard] in Config.toml). They are added to
// the pad of their port here, so a gamepad and the keyboard can drive the same port. aurora's own keyboard mode stays
// off on every port: a port in that mode ignores its gamepad.
//
// OPGA_PAD_SCRIPT (testing): timed button presses OR'd into port 0, "seconds:BUTTON[+BUTTON]:duration;..." counted
// from the first PADRead, e.g. "4:A:0.2;6:START:0.2". Buttons: A B X Y Z L R START UP DOWN LEFT RIGHT. A time written
// "+seconds" counts from the script anchor instead (OpgaPad::SetScriptAnchor, hle/opga/pad_script.h; the direct test
// entry OPGA_TEST_ENTER sets it when its scene is up, mods/test_entry.h); such presses wait until it is set. A time
// ending in 'f' counts game frames instead of seconds ("+120f:R:30f": 120 PADReads after the anchor, held for 30; the
// game polls once a frame), and so does its duration (its 'f' may be left out): on a loaded machine the game runs slower
// than the host clock and a press timed in seconds meets another frame of the game.
// OPGA_PAD_ISOLATE=1 (testing): real devices are ignored; only OPGA_PAD_SCRIPT reaches the game.
// OPGA_INPUT_SCRIPT (testing): timed host input pushed as real SDL events, so it takes the same path as a keyboard and
// mouse (input_mapping.h, the F10 page), "seconds:INPUT[:duration];...": KEY_<SDL scancode name> (KEY_W, KEY_Space,
// KEY_Return, KEY_Escape, KEY_Tab, KEY_Up ...), MOUSE_LEFT / MOUSE_RIGHT / MOUSE_MIDDLE /
// MOUSE_X1 / MOUSE_X2, WHEEL_UP / WHEEL_DOWN (one
// notch), DRAG_<dx>_<dy> (middle button held for the duration, the mouse moving dx, dy pixels per PADRead),
// PAD<n>_<control> (an emulated controller, virtual_pads.h), CLICK_<item> (a control of the F10 Controls page by its test
// name, settings_overlay.h),
// MOVE_<x>_<y> (pointer to that place in the window; later MOUSE_ clicks land there, for the F10 pages;
// the window must not have the focus, else the overlay follows the real pointer). A time written "+seconds" counts from
// the script anchor, as in OPGA_PAD_SCRIPT (such inputs wait until it is set); "<n>f" times and durations count game
// frames, as there ("+120f:KEY_E:360f"; a frame item's default duration is 6 frames). Each input logs "PAD: input script
// <input> at <s> s" and "... begins at game frame <n> of the anchor (PADRead <n>)". Keyboard and mouse events reach the
// game only while nothing holds the input (InputBindings::InputBlocked: the F10 bar, the exit prompt, the mapping wizard,
// or the startup screen of a windowed run; settings_overlay.cpp logs "PAD: input blocked / free (...)" on each change).
#include "hle_stubs.h"
#include "hle/opga/pad_script.h"
#include "button_prompts.h"
#include "input_bindings.h"
#include "input_mapping.h"
#include "pad_mapping.h"
#include "memory.h"
#include "runtime_log.h"
#include "settings_overlay.h"
#include "virtual_pads.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#include <dolphin/pad.h>
#include "mods/points/input.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {
std::atomic<bool> g_rumbleEnabled{true};

constexpr uint32_t kGuestPadStatusSize = 0xCu;

// OPGA_PAD_SCRIPT ----------------------------------------------------------------------------------------------
struct ScriptedPress {
    double start;
    double duration;
    uint16_t buttons;
    bool anchored = false;  // "+seconds": counted from the script anchor
    bool frames = false;    // "<n>f": start and duration count game frames (PADReads), not seconds
};

// The script anchor in seconds of the script clock; negative until OpgaPad::SetScriptAnchor.
std::atomic<double> g_scriptAnchor{-1.0};

// PADReads so far (the game polls once per frame: the frame clock of "<n>f" times) and the count at the anchor.
std::atomic<uint64_t> g_padReads{0};
std::atomic<int64_t> g_anchorRead{-1};

// A script time: seconds, or game frames when it ends in 'f' ("120f").
double ScriptNumber(const std::string& text, bool& frames)
{
    std::string t = text;
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    frames = !t.empty() && (t.back() == 'f' || t.back() == 'F');
    if (frames) t.pop_back();
    return std::atof(t.c_str());
}

// The frame clock of a frame item: PADReads since the anchor ("+") or since the first PADRead; negative while an anchored
// item waits for the anchor.
double FrameClock(bool anchored)
{
    const uint64_t reads = g_padReads.load(std::memory_order_relaxed);
    if (!anchored) return static_cast<double>(reads) - 1.0;
    const int64_t at = g_anchorRead.load(std::memory_order_relaxed);
    return at < 0 ? -1.0 : static_cast<double>(static_cast<int64_t>(reads) - at);
}

uint16_t ButtonByName(const std::string& name)
{
    static const struct { const char* name; uint16_t bit; } kButtons[] = {
        {"A", PAD_BUTTON_A},         {"B", PAD_BUTTON_B},       {"X", PAD_BUTTON_X},
        {"Y", PAD_BUTTON_Y},         {"Z", PAD_TRIGGER_Z},      {"L", PAD_TRIGGER_L},
        {"R", PAD_TRIGGER_R},        {"START", PAD_BUTTON_START}, {"UP", PAD_BUTTON_UP},
        {"DOWN", PAD_BUTTON_DOWN},   {"LEFT", PAD_BUTTON_LEFT}, {"RIGHT", PAD_BUTTON_RIGHT},
    };
    std::string upper;
    for (char c : name) {
        if (c != ' ') upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    for (const auto& b : kButtons) {
        if (upper == b.name) return b.bit;
    }
    RT_LOGF(RT_TAG_HLE, "PAD: OPGA_PAD_SCRIPT has an unknown button \"%s\"\n", name.c_str());
    return 0;
}

std::vector<ScriptedPress> ParseScript(const char* text)
{
    std::vector<ScriptedPress> presses;
    std::string all = text ? text : "";
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find(';', pos);
        if (end == std::string::npos) end = all.size();
        const std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        const size_t c1 = item.find(':');
        const size_t c2 = c1 == std::string::npos ? std::string::npos : item.find(':', c1 + 1);
        if (c2 == std::string::npos) continue;
        const bool anchored = c1 > 0 && item[0] == '+';
        bool frames = false, durationFrames = false;
        const double start = ScriptNumber(item.substr(anchored ? 1 : 0, c1 - (anchored ? 1 : 0)), frames);
        // A frame item's duration counts frames too (its 'f' may be left out); a seconds item's duration is seconds.
        const double duration = ScriptNumber(item.substr(c2 + 1), durationFrames);
        if (durationFrames && !frames) {
            RT_LOGF(RT_TAG_HLE, "PAD: OPGA_PAD_SCRIPT item \"%s\": a frame duration needs a frame time; skipped\n", item.c_str());
            continue;
        }
        ScriptedPress press{start, duration, 0, anchored, frames};
        std::string names = item.substr(c1 + 1, c2 - c1 - 1);
        size_t p = 0;
        while (p <= names.size()) {
            size_t q = names.find('+', p);
            if (q == std::string::npos) q = names.size();
            press.buttons |= ButtonByName(names.substr(p, q - p));
            p = q + 1;
        }
        if (press.buttons != 0 && press.duration > 0) presses.push_back(press);
    }
    return presses;
}

using ScriptClock = std::chrono::steady_clock;

// The script clock starts at the first call (the first PADRead).
ScriptClock::time_point ScriptStart()
{
    static const ScriptClock::time_point start = ScriptClock::now();
    return start;
}

uint16_t ScriptedButtons()
{
    static const std::vector<ScriptedPress> script = ParseScript(std::getenv("OPGA_PAD_SCRIPT"));
    if (script.empty()) return 0;
    const double now = std::chrono::duration<double>(ScriptClock::now() - ScriptStart()).count();
    const double anchor = g_scriptAnchor.load(std::memory_order_relaxed);
    uint16_t buttons = 0;
    for (const ScriptedPress& press : script) {
        if (press.frames) {
            const double frame = FrameClock(press.anchored);
            if (frame >= 0.0 && frame >= press.start && frame < press.start + press.duration) buttons |= press.buttons;
            continue;
        }
        if (press.anchored && anchor < 0.0) continue;
        const double at = press.anchored ? anchor + press.start : press.start;
        if (now >= at && now < at + press.duration) buttons |= press.buttons;
    }
    static uint16_t lastLogged = 0;
    if (buttons != lastLogged) {
        lastLogged = buttons;
        RT_LOGF(RT_TAG_HLE, "PAD: script buttons 0x%04X at %.2f s\n", buttons, now);
        RT_LOGF(RT_TAG_HLE, "PAD: script buttons 0x%04X at game frame %.0f of the anchor (PADRead %llu)\n", buttons,
                FrameClock(true), static_cast<unsigned long long>(g_padReads.load(std::memory_order_relaxed)));
    }
    return buttons;
}

// OPGA_INPUT_SCRIPT --------------------------------------------------------------------------------------------
struct ScriptedInput {
    double start;
    double duration;
    std::string what;
    bool begun = false;
    int stage = 0;
    bool ended = false;
    bool anchored = false;  // "+seconds": counted from the script anchor (start is moved to this clock once it is set)
    bool frames = false;    // "<n>f": start and duration count game frames (PADReads), not seconds
};

std::vector<ScriptedInput> ParseInputScript(const char* text)
{
    std::vector<ScriptedInput> inputs;
    std::string all = text ? text : "";
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find(';', pos);
        if (end == std::string::npos) end = all.size();
        const std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        const size_t c1 = item.find(':');
        if (c1 == std::string::npos) continue;
        const size_t c2 = item.find(':', c1 + 1);
        const bool anchored = c1 > 0 && item[0] == '+';
        bool frames = false, durationFrames = false;
        const double start = ScriptNumber(item.substr(anchored ? 1 : 0, c1 - (anchored ? 1 : 0)), frames);
        // A frame item's duration counts frames too (its 'f' may be left out; the default is 6 frames, 0.1 s).
        double duration = frames ? 6.0 : 0.1;
        if (c2 != std::string::npos) duration = ScriptNumber(item.substr(c2 + 1), durationFrames);
        if (durationFrames && !frames) {
            RT_LOGF(RT_TAG_HLE, "PAD: OPGA_INPUT_SCRIPT item \"%s\": a frame duration needs a frame time; skipped\n",
                    item.c_str());
            continue;
        }
        ScriptedInput in{start, duration, item.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1)};
        in.anchored = anchored;
        in.frames = frames;
        if (!in.what.empty()) inputs.push_back(in);
    }
    return inputs;
}

void PushKey(SDL_Scancode code, bool down)
{
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = code;
    ev.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
    ev.key.down = down;
    SDL_PushEvent(&ev);
}

// Set by MOVE_<x>_<y>. The settings overlay only takes mouse events that name its window.
struct ScriptedPointer {
    SDL_WindowID window = 0;
    float x = 320;
    float y = 240;
} g_scriptedPointer;

void PushPointerMove(const char* position)
{
    int count = 0;
    if (SDL_Window** windows = SDL_GetWindows(&count)) {
        if (count > 0) g_scriptedPointer.window = SDL_GetWindowID(windows[0]);
        SDL_free(windows);
    }
    std::sscanf(position, "%f_%f", &g_scriptedPointer.x, &g_scriptedPointer.y);
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.windowID = g_scriptedPointer.window;
    ev.motion.x = g_scriptedPointer.x;
    ev.motion.y = g_scriptedPointer.y;
    SDL_PushEvent(&ev);
}

void PushMouseButton(Uint8 button, bool down)
{
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = button;
    ev.button.down = down;
    ev.button.clicks = 1;
    ev.button.windowID = g_scriptedPointer.window;
    ev.button.x = g_scriptedPointer.x;
    ev.button.y = g_scriptedPointer.y;
    SDL_PushEvent(&ev);
}

// Pushes the scripted SDL events that are due; called once per PADRead (the game polls once per frame).
void RunInputScript()
{
    static std::vector<ScriptedInput> script = ParseInputScript(std::getenv("OPGA_INPUT_SCRIPT"));
    if (script.empty()) return;
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point start = Clock::now();
    const double now = std::chrono::duration<double>(Clock::now() - start).count();
    const double anchor = g_scriptAnchor.load(std::memory_order_relaxed);
    for (ScriptedInput& in : script) {
        // The item's clock: seconds of this script's clock, or game frames (PADReads) for an "<n>f" item.
        double clock = now;
        if (in.frames) {
            clock = FrameClock(in.anchored);
            if (clock < 0.0) continue;
        } else if (in.anchored) {
            if (anchor < 0.0) continue;
            // The anchor is on the pad script's clock (ScriptStart); this script's clock started at its first call.
            const double padNow = std::chrono::duration<double>(ScriptClock::now() - ScriptStart()).count();
            in.start += anchor - (padNow - now);
            in.anchored = false;
        }
        if (in.ended || clock < in.start) continue;
        const bool wheel = in.what == "WHEEL_UP" || in.what == "WHEEL_DOWN";
        const bool drag = in.what.rfind("DRAG_", 0) == 0;
        Uint8 mouseButton = 0;
        if (in.what == "MOUSE_LEFT") mouseButton = SDL_BUTTON_LEFT;
        if (in.what == "MOUSE_RIGHT") mouseButton = SDL_BUTTON_RIGHT;
        if (in.what == "MOUSE_MIDDLE" || drag) mouseButton = SDL_BUTTON_MIDDLE;
        if (in.what == "MOUSE_X1") mouseButton = SDL_BUTTON_X1;
        if (in.what == "MOUSE_X2") mouseButton = SDL_BUTTON_X2;
        const bool pad = in.what.rfind("PAD", 0) == 0;
        SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
        if (in.what.rfind("KEY_", 0) == 0) key = SDL_GetScancodeFromName(in.what.substr(4).c_str());
        if (!in.begun) {
            in.begun = true;
            RT_LOGF(RT_TAG_HLE, "PAD: input script %s at %.2f s\n", in.what.c_str(), now);
            RT_LOGF(RT_TAG_HLE, "PAD: input script %s begins at game frame %.0f of the anchor (PADRead %llu)\n",
                    in.what.c_str(), FrameClock(true),
                    static_cast<unsigned long long>(g_padReads.load(std::memory_order_relaxed)));
            if (wheel) {
                SDL_Event ev{};
                ev.type = SDL_EVENT_MOUSE_WHEEL;
                ev.wheel.y = in.what == "WHEEL_UP" ? 1.0f : -1.0f;
                ev.wheel.integer_y = in.what == "WHEEL_UP" ? 1 : -1;
                ev.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
                SDL_PushEvent(&ev);
                in.ended = true;
                continue;
            }
            if (in.what.rfind("CLICK_", 0) == 0) {
                settings_overlay::RevealTestItem(in.what.c_str() + 6);
                continue;
            }
            if (in.what.rfind("MOVE_", 0) == 0) {
                PushPointerMove(in.what.c_str() + 5);
                in.ended = true;
                continue;
            }
            if (mouseButton) PushMouseButton(mouseButton, true);
            else if (pad && VirtualPads::Set(in.what, true)) {}
            else if (key != SDL_SCANCODE_UNKNOWN) PushKey(key, true);
            else RT_LOGF(RT_TAG_HLE, "PAD: input script: unknown input \"%s\"\n", in.what.c_str());
        }
        // Scrolled into view, pointed at after 40 % of the duration, pressed after 70 %, released at its end. The pointer
        // has to arrive in a frame before the press.
        if (in.what.rfind("CLICK_", 0) == 0) {
            const double part = (clock - in.start) / in.duration;
            float x = 0, y = 0;
            if (in.stage == 0 && part >= 0.4) {
                if (settings_overlay::TestItemPosition(in.what.c_str() + 6, x, y)) {
                    PushPointerMove((std::to_string(x) + "_" + std::to_string(y)).c_str());
                    in.stage = 1;
                } else {
                    RT_LOGF(RT_TAG_HLE, "PAD: input script: no item \"%s\" on screen\n", in.what.c_str() + 6);
                    in.ended = true;
                }
            } else if (in.stage == 1 && part >= 0.7) {
                PushMouseButton(SDL_BUTTON_LEFT, true);
                in.stage = 2;
            } else if (in.stage == 2 && part >= 1.0) {
                PushMouseButton(SDL_BUTTON_LEFT, false);
                in.ended = true;
            }
            continue;
        }
        if (drag && clock < in.start + in.duration) {
            float dx = 0, dy = 0;
            std::sscanf(in.what.c_str() + 5, "%f_%f", &dx, &dy);
            SDL_Event ev{};
            ev.type = SDL_EVENT_MOUSE_MOTION;
            ev.motion.state = SDL_BUTTON_MMASK;
            ev.motion.x = 320;
            ev.motion.y = 240;
            ev.motion.xrel = dx;
            ev.motion.yrel = dy;
            SDL_PushEvent(&ev);
        }
        if (clock >= in.start + in.duration) {
            in.ended = true;
            if (mouseButton) PushMouseButton(mouseButton, false);
            else if (pad) VirtualPads::Set(in.what, false);
            else if (key != SDL_SCANCODE_UNKNOWN) PushKey(key, false);
        }
    }
    static bool finished = false;
    if (!finished && std::all_of(script.begin(), script.end(), [](const ScriptedInput& in) { return in.ended; })) {
        finished = true;
        RT_LOGF(RT_TAG_HLE, "PAD: input script finished\n");
    }
}

constexpr uint32_t kGameInputRecord = 0x80392430;  // the game's decoded record of port 0 (see PAD__Read_HLE)
constexpr uint32_t kGameInputRecordSize = 0x34;

void WriteGuestStatus(uint32_t addr, const PADStatus& status)
{
    Memory::Write16(addr + 0x0u, status.button);
    Memory::Write8(addr + 0x2u, static_cast<uint8_t>(status.stickX));
    Memory::Write8(addr + 0x3u, static_cast<uint8_t>(status.stickY));
    Memory::Write8(addr + 0x4u, static_cast<uint8_t>(status.substickX));
    Memory::Write8(addr + 0x5u, static_cast<uint8_t>(status.substickY));
    Memory::Write8(addr + 0x6u, status.triggerL);
    Memory::Write8(addr + 0x7u, status.triggerR);
    Memory::Write8(addr + 0x8u, status.analogA);
    Memory::Write8(addr + 0x9u, status.analogB);
    Memory::Write8(addr + 0xAu, static_cast<uint8_t>(status.err));
    Memory::Write8(addr + 0xBu, 0);
}
} // namespace

void OpgaPad::SetScriptAnchor()
{
    // The clock's start first: with no pad script it starts here, and now() read before it would give a negative anchor
    // (which counts as unset, so no "+seconds" input would ever run).
    const ScriptClock::time_point start = ScriptStart();
    const double now = std::chrono::duration<double>(ScriptClock::now() - start).count();
    double expected = -1.0;
    if (g_scriptAnchor.compare_exchange_strong(expected, now)) {
        const uint64_t reads = g_padReads.load(std::memory_order_relaxed);
        g_anchorRead.store(static_cast<int64_t>(reads), std::memory_order_relaxed);
        RT_LOGF(RT_TAG_HLE, "PAD: script anchor at %.2f s (PADRead %llu)\n", now, static_cast<unsigned long long>(reads));
    }
}

// Vibration switch set from the settings overlay.
extern "C" bool PAD_HLE_RumbleEnabled()
{
    return g_rumbleEnabled.load(std::memory_order_relaxed);
}

extern "C" void PAD_HLE_SetRumbleEnabled(bool enabled)
{
    g_rumbleEnabled.store(enabled, std::memory_order_relaxed);
}

// BOOL PADInit(void)
extern "C" uint32_t PAD__Init_HLE()
{
    const BOOL ok = PADInit();
    static std::once_flag once;
    std::call_once(once, [] {
        for (u32 port = 0; port < PAD_CHANMAX; ++port) PADSetKeyboardActive(port, FALSE);
        InputMapping::Load();
        VirtualPads::AttachFromEnvironment();
        RT_LOG(RT_TAG_HLE) << "PAD: initialized (aurora PAD, keyboard and mouse on port " << InputMapping::Port() << ")"
                           << std::endl;
    });
    return ok ? 1u : 0u;
}
OPGA_PLATFORM(0x80205C2C, PAD__Init_HLE);

// u32 PADRead(PADStatus status[4]): returns the motor-support bits.
extern "C" uint32_t PAD__Read_HLE(uint32_t statusArray)
{
    if (statusArray == 0 || !Memory::Contains(statusArray, kGuestPadStatusSize * PAD_CHANMAX)) return 0;
    g_padReads.fetch_add(1, std::memory_order_relaxed);  // the frame clock of "<n>f" script times
    RunInputScript();
    // The game's own decoded input from the previous poll: 802578D8 (called by the poll 80257BFC after
    // PADRead) turns each PADStatus into a 0x34-byte record at 0x80392430 + port * 0x34 whose +0x4 word holds the game's
    // button bits (D-pad 1 / 2 / 4 / 8 = up / down / left / right, START 0x40, control stick 0x80 / 0x100 / 0x200 /
    // 0x400 = up / down / left / right, C-stick 0x800 / 0x1000 / 0x2000 / 0x4000, analog L / R past 8: 0x10 / 0x20,
    // A 0x8000, B 0x10000, X 0x20000, Y 0x40000, Z 0x80000, L 0x100000, R 0x200000; table 0x80356820). Logged on change.
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        static uint32_t lastGameButtons[PAD_CHANMAX] = {};
        const uint32_t record = kGameInputRecord + port * kGameInputRecordSize;
        if (!Memory::Contains(record, 8)) continue;
        if (const uint32_t game = Memory::Read32(record + 4); game != lastGameButtons[port]) {
            lastGameButtons[port] = game;
            RT_LOGF(RT_TAG_HLE, "PAD: game input port %u = 0x%08X\n", port, game);
        }
    }
    PADStatus status[PAD_CHANMAX]{};
    const uint32_t motorBits = PADRead(status);
    // OPGA_PAD_ISOLATE=1 (testing): real controllers, keyboard and mouse are ignored, so a scripted run cannot be
    // disturbed by whoever is at the machine (the game window takes the focus when it opens). Only OPGA_PAD_SCRIPT
    // reaches the game; port 0 reads as a connected, idle controller.
    static const bool isolate = [] { const char* v = std::getenv("OPGA_PAD_ISOLATE"); return v != nullptr && *v == '1'; }();
    if (isolate) {
        for (PADStatus& s : status) {
            std::memset(&s, 0, sizeof(s));
            s.err = PAD_ERR_NO_CONTROLLER;
        }
        status[0].err = PAD_ERR_NONE;
    } else {
        for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
            const PADStatus& s = status[port];
            if (s.button != 0 || s.stickX != 0 || s.stickY != 0 || s.substickX != 0 || s.substickY != 0 ||
                s.triggerL > 100 || s.triggerR > 100) {
                ButtonPrompts::NoteUse(port, ButtonPrompts::Device::Gamepad);
            }
        }
        PadMapping::NoteLeftClickButton(status, !InputBindings::InputBlocked());
        mods::points::input::FirePadRead();  // input.pad_read: the menu pointer's fight state and left button
        if (const int port = InputMapping::Port(); port >= 0) {
            if (InputMapping::Apply(status[port])) ButtonPrompts::NoteUse(port, ButtonPrompts::Device::Keyboard);
            status[port].err = PAD_ERR_NONE;
        }
    }
    ButtonPrompts::Update();
    if (InputBindings::InputBlocked()) {
        // The settings overlay has the controls: the game sees an idle controller.
        for (PADStatus& s : status) {
            const s8 err = s.err;
            std::memset(&s, 0, sizeof(s));
            s.err = err;
        }
    }
    if (const uint16_t scripted = ScriptedButtons(); scripted != 0) {
        status[0].button |= scripted;
        status[0].err = PAD_ERR_NONE;
    }
    for (uint32_t i = 0; i < PAD_CHANMAX; ++i) WriteGuestStatus(statusArray + i * kGuestPadStatusSize, status[i]);
    // Log each port's guest entry, read back from guest memory, whenever buttons, sticks or triggers change (the
    // err / analog A / B bytes are left out so an idle controller does not log every frame).
    static uint8_t last[PAD_CHANMAX][8] = {};
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        const uint32_t entry = statusArray + port * kGuestPadStatusSize;
        uint8_t now[8];
        for (uint32_t b = 0; b < 8; ++b) now[b] = Memory::Read8(entry + b);
        if (std::memcmp(now, last[port], sizeof(now)) == 0) continue;
        std::memcpy(last[port], now, sizeof(now));
        char bytes[3 * kGuestPadStatusSize + 1] = {};
        for (uint32_t b = 0; b < kGuestPadStatusSize; ++b) {
            std::snprintf(bytes + 3 * b, 4, "%02X ", Memory::Read8(entry + b));
        }
        RT_LOGF(RT_TAG_HLE, "PAD: PADRead port %u at 0x%08X = %s\n", port, entry, bytes);
    }
    return motorBits;
}
OPGA_PLATFORM(0x80205D7C, PAD__Read_HLE);

// void PADControlMotor(s32 chan, u32 command)
extern "C" void PAD__ControlMotor_HLE(uint32_t chan, uint32_t command)
{
    if (chan >= PAD_CHANMAX) return;
    if (!g_rumbleEnabled.load(std::memory_order_relaxed) && command == PAD_MOTOR_RUMBLE) command = PAD_MOTOR_STOP;
    PADControlMotor(chan, command);
}
OPGA_PLATFORM(0x8020607C, PAD__ControlMotor_HLE);

extern "C" uint32_t PAD__Reset_HLE(uint32_t mask)
{
    return PADReset(mask) ? 1u : 0u;
}
OPGA_PLATFORM(0x80205A08, PAD__Reset_HLE);

extern "C" uint32_t PAD__Recalibrate_HLE(uint32_t mask)
{
    return PADRecalibrate(mask) ? 1u : 0u;
}
OPGA_PLATFORM(0x80205B18, PAD__Recalibrate_HLE);
