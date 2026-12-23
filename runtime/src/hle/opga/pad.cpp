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
// Keyboard and mouse (port 0, milestone M6). aurora starts with no keys bound, so PADInit installs this scheme before
// aurora reads the user's saved bindings (<user data>/keyboard_bindings.dat, which wins):
//   left mouse = A (accept, first attack chain), right mouse = B (back, throw), F = X (second attack chain),
//   Space = Y (jump), Q = L (super / support attacks, also the analog L trigger), E = R (range attacks, analog
//   R trigger), Tab = Z, Return = START, arrow keys = D-pad, W / A / S / D = main stick, I / J / K / L = C-stick.
// The runtime adds what aurora's bindings cannot express (MouseLayer below): the mouse wheel presses D-pad up / down
// once per notch (menus and lists), dragging with the middle mouse button held tilts the C-stick (camera) by how far
// the mouse moved since the button went down (100 px = full tilt; releasing centres it), and Esc is a
// second START key while the F10 overlay is closed. The middle button itself presses nothing (the game has no
// lock-on: its Command Chart lists none).
//
// OPGA_PAD_SCRIPT (testing): timed button presses OR'd into port 0, "seconds:BUTTON[+BUTTON]:duration;..." counted
// from the first PADRead, e.g. "4:A:0.2;6:START:0.2". Buttons: A B X Y Z L R START UP DOWN LEFT RIGHT.
// OPGA_PAD_ISOLATE=1 (testing): real devices are ignored; only OPGA_PAD_SCRIPT reaches the game.
// OPGA_INPUT_SCRIPT (testing): timed host input pushed as real SDL events, so it takes the same path as a keyboard and
// mouse (aurora's bindings and MouseLayer), "seconds:INPUT[:duration];...": KEY_<SDL scancode name> (KEY_W, KEY_Space,
// KEY_Return, KEY_Escape, KEY_Tab, KEY_Up ...), MOUSE_LEFT / MOUSE_RIGHT / MOUSE_MIDDLE, WHEEL_UP / WHEEL_DOWN (one
// notch), DRAG_<dx>_<dy> (middle button held for the duration, the mouse moving dx, dy pixels per PADRead),
// MOVE_<x>_<y> (pointer to that place in the window; later MOUSE_ clicks land there, for the F10 pages;
// the window must not have the focus, else the overlay follows the real pointer).
#include "hle_stubs.h"
#include "input_bindings.h"
#include "memory.h"
#include "runtime_log.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#include <dolphin/pad.h>

#include <algorithm>
#include <atomic>
#include <cmath>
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

PADDefaultKeyBindings OpgaKeyboardDefaults()
{
    PADDefaultKeyBindings bindings{};
    const PADKeyButtonBinding buttons[PAD_BUTTON_COUNT] = {
        {PAD_KEY_MOUSE_LEFT, PAD_BUTTON_A},   {PAD_KEY_MOUSE_RIGHT, PAD_BUTTON_B},
        {SDL_SCANCODE_F, PAD_BUTTON_X},       {SDL_SCANCODE_SPACE, PAD_BUTTON_Y},
        {SDL_SCANCODE_TAB, PAD_TRIGGER_Z},    {SDL_SCANCODE_Q, PAD_TRIGGER_L},
        {SDL_SCANCODE_E, PAD_TRIGGER_R},      {SDL_SCANCODE_RETURN, PAD_BUTTON_START},
        {SDL_SCANCODE_UP, PAD_BUTTON_UP},     {SDL_SCANCODE_DOWN, PAD_BUTTON_DOWN},
        {SDL_SCANCODE_LEFT, PAD_BUTTON_LEFT}, {SDL_SCANCODE_RIGHT, PAD_BUTTON_RIGHT},
    };
    const PADKeyAxisBinding axes[PAD_AXIS_COUNT] = {
        {SDL_SCANCODE_D, PAD_AXIS_LEFT_X_POS, 100}, {SDL_SCANCODE_A, PAD_AXIS_LEFT_X_NEG, 100},
        {SDL_SCANCODE_W, PAD_AXIS_LEFT_Y_POS, 100}, {SDL_SCANCODE_S, PAD_AXIS_LEFT_Y_NEG, 100},
        {SDL_SCANCODE_L, PAD_AXIS_RIGHT_X_POS, 100}, {SDL_SCANCODE_J, PAD_AXIS_RIGHT_X_NEG, 100},
        {SDL_SCANCODE_I, PAD_AXIS_RIGHT_Y_POS, 100}, {SDL_SCANCODE_K, PAD_AXIS_RIGHT_Y_NEG, 100},
        {SDL_SCANCODE_Q, PAD_AXIS_TRIGGER_L, 100},  {SDL_SCANCODE_E, PAD_AXIS_TRIGGER_R, 100},
    };
    std::memcpy(bindings.buttons, buttons, sizeof(buttons));
    std::memcpy(bindings.axes, axes, sizeof(axes));
    return bindings;
}

// MouseLayer: host input aurora's key bindings do not cover. Fed from the settings overlay's SDL event loop
// (PAD_HLE_OnSdlEvent), applied to port 0 in PADRead.
struct MouseLayer {
    std::mutex mutex;
    bool escape = false;      // Esc held: START
    bool middle = false;      // middle button held: drag moves the C-stick
    float dragX = 0, dragY = 0; // mouse travel since the middle button went down (a virtual stick)
    int wheelQueue = 0;       // notches not yet pressed: > 0 up, < 0 down
    int pulseFrames = 0;      // > 0: D-pad held for this many more reads; < 0: gap reads before the next notch
    uint16_t pulseButton = 0;
    uint32_t leftClicks = 0;  // presses so far (the credits skip, credits.cpp)
};
MouseLayer& Mouse() { static MouseLayer layer; return layer; }

constexpr int kWheelPressReads = 3;  // one notch = D-pad held for 3 PADReads (one per frame), then 3 released
constexpr float kDragFullTilt = 100.0f;  // pixels of drag from where the middle button went down = full C-stick tilt

void ApplyMouseLayer(PADStatus& status)
{
    MouseLayer& m = Mouse();
    std::lock_guard<std::mutex> lock(m.mutex);
    if (m.escape) status.button |= PAD_BUTTON_START;
    if (m.pulseFrames == 0 && m.wheelQueue != 0) {
        m.pulseButton = m.wheelQueue > 0 ? PAD_BUTTON_UP : PAD_BUTTON_DOWN;
        m.wheelQueue += m.wheelQueue > 0 ? -1 : 1;
        m.pulseFrames = kWheelPressReads;
    }
    if (m.pulseFrames > 0) {
        status.button |= m.pulseButton;
        if (--m.pulseFrames == 0) m.pulseFrames = -kWheelPressReads;
    } else if (m.pulseFrames < 0) {
        ++m.pulseFrames;
    }
    if (m.middle && (m.dragX != 0 || m.dragY != 0)) {
        const auto clampStick = [](float v) { return static_cast<s8>(std::clamp(std::lround(v), -127l, 127l)); };
        const s8 x = clampStick(m.dragX * 127.0f / kDragFullTilt);
        const s8 y = clampStick(-m.dragY * 127.0f / kDragFullTilt);  // screen y grows downward; stick up is positive
        if (std::abs(x) > std::abs(status.substickX)) status.substickX = x;
        if (std::abs(y) > std::abs(status.substickY)) status.substickY = y;
    }
}

// OPGA_PAD_SCRIPT ----------------------------------------------------------------------------------------------
struct ScriptedPress {
    double start;
    double duration;
    uint16_t buttons;
};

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
        ScriptedPress press{std::atof(item.substr(0, c1).c_str()), std::atof(item.substr(c2 + 1).c_str()), 0};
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

uint16_t ScriptedButtons()
{
    static const std::vector<ScriptedPress> script = ParseScript(std::getenv("OPGA_PAD_SCRIPT"));
    if (script.empty()) return 0;
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point start = Clock::now();
    const double now = std::chrono::duration<double>(Clock::now() - start).count();
    uint16_t buttons = 0;
    for (const ScriptedPress& press : script) {
        if (now >= press.start && now < press.start + press.duration) buttons |= press.buttons;
    }
    static uint16_t lastLogged = 0;
    if (buttons != lastLogged) {
        lastLogged = buttons;
        RT_LOGF(RT_TAG_HLE, "PAD: script buttons 0x%04X at %.2f s\n", buttons, now);
    }
    return buttons;
}

// OPGA_INPUT_SCRIPT --------------------------------------------------------------------------------------------
struct ScriptedInput {
    double start;
    double duration;
    std::string what;
    bool begun = false;
    bool ended = false;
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
        ScriptedInput in{std::atof(item.substr(0, c1).c_str()),
                         c2 == std::string::npos ? 0.1 : std::atof(item.substr(c2 + 1).c_str()),
                         item.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1)};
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
    for (ScriptedInput& in : script) {
        if (in.ended || now < in.start) continue;
        const bool wheel = in.what == "WHEEL_UP" || in.what == "WHEEL_DOWN";
        const bool drag = in.what.rfind("DRAG_", 0) == 0;
        Uint8 mouseButton = 0;
        if (in.what == "MOUSE_LEFT") mouseButton = SDL_BUTTON_LEFT;
        if (in.what == "MOUSE_RIGHT") mouseButton = SDL_BUTTON_RIGHT;
        if (in.what == "MOUSE_MIDDLE" || drag) mouseButton = SDL_BUTTON_MIDDLE;
        SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
        if (in.what.rfind("KEY_", 0) == 0) key = SDL_GetScancodeFromName(in.what.substr(4).c_str());
        if (!in.begun) {
            in.begun = true;
            RT_LOGF(RT_TAG_HLE, "PAD: input script %s at %.2f s\n", in.what.c_str(), now);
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
            if (in.what.rfind("MOVE_", 0) == 0) {
                PushPointerMove(in.what.c_str() + 5);
                in.ended = true;
                continue;
            }
            if (mouseButton) PushMouseButton(mouseButton, true);
            else if (key != SDL_SCANCODE_UNKNOWN) PushKey(key, true);
            else RT_LOGF(RT_TAG_HLE, "PAD: input script: unknown input \"%s\"\n", in.what.c_str());
        }
        if (drag && now < in.start + in.duration) {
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
        if (now >= in.start + in.duration) {
            in.ended = true;
            if (mouseButton) PushMouseButton(mouseButton, false);
            else if (key != SDL_SCANCODE_UNKNOWN) PushKey(key, false);
        }
    }
}

constexpr uint32_t kGameInputRecord = 0x80392430;  // port 0's decoded record (see PAD__Read_HLE)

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

// SDL events the settings overlay sees while it does not hold the input (settings_overlay.cpp HandleEvents).
extern "C" void PAD_HLE_OnSdlEvent(const SDL_Event* event)
{
    if (!event) return;
    MouseLayer& m = Mouse();
    std::lock_guard<std::mutex> lock(m.mutex);
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event->key.scancode == SDL_SCANCODE_ESCAPE && !event->key.repeat) m.escape = event->key.down;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event->button.button == SDL_BUTTON_MIDDLE) {
            m.middle = event->button.down;
            m.dragX = m.dragY = 0;
        }
        if (event->button.button == SDL_BUTTON_LEFT && event->button.down) ++m.leftClicks;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (m.middle) {
            m.dragX = std::clamp(m.dragX + event->motion.xrel, -kDragFullTilt, kDragFullTilt);
            m.dragY = std::clamp(m.dragY + event->motion.yrel, -kDragFullTilt, kDragFullTilt);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        const float notches = event->wheel.integer_y != 0 ? static_cast<float>(event->wheel.integer_y) : event->wheel.y;
        const int n = static_cast<int>(std::lround(event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -notches : notches));
        m.wheelQueue = std::clamp(m.wheelQueue + n, -8, 8);
        break;
    }
    default:
        break;
    }
}

// Releases everything the mouse layer holds (the overlay took the input, or the window lost focus).
extern "C" void PAD_HLE_ResetMouseLayer()
{
    MouseLayer& m = Mouse();
    std::lock_guard<std::mutex> lock(m.mutex);
    m.escape = m.middle = false;
    m.dragX = m.dragY = 0;
    m.wheelQueue = 0;
}

// Left mouse button presses the game was given since the start (none while the overlay holds the input).
uint32_t PAD_HLE_LeftClicks()
{
    MouseLayer& m = Mouse();
    std::lock_guard<std::mutex> lock(m.mutex);
    return m.leftClicks;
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
    static std::once_flag once;
    std::call_once(once, [] {
        const PADDefaultKeyBindings defaults = OpgaKeyboardDefaults();
        PADSetDefaultKeyBindings(0, &defaults);
    });
    const BOOL ok = PADInit();
    PADSetKeyboardActive(0, TRUE);
    RT_LOG(RT_TAG_HLE) << "PAD: initialized (aurora PAD, keyboard on port 0)" << std::endl;
    return ok ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(80205C2C, PAD__Init_HLE, uint32_t, (), ());

// u32 PADRead(PADStatus status[4]): returns the motor-support bits.
extern "C" uint32_t PAD__Read_HLE(uint32_t statusArray)
{
    if (statusArray == 0 || !Memory::Contains(statusArray, kGuestPadStatusSize * PAD_CHANMAX)) return 0;
    RunInputScript();
    // The game's own decoded input for port 0 from the previous poll: 802578D8 (called by the poll 80257BFC after
    // PADRead) turns each PADStatus into a 0x34-byte record at 0x80392430 + port * 0x34 whose +0x4 word holds the game's
    // button bits (D-pad 1 / 2 / 4 / 8 = up / down / left / right, START 0x40, control stick 0x80 / 0x100 / 0x200 /
    // 0x400 = up / down / left / right, C-stick 0x800 / 0x1000 / 0x2000 / 0x4000, analog L / R past 8: 0x10 / 0x20,
    // A 0x8000, B 0x10000, X 0x20000, Y 0x40000, Z 0x80000, L 0x100000, R 0x200000; table 0x80356820). Logged on change.
    if (Memory::Contains(kGameInputRecord, 8)) {
        static uint32_t lastGameButtons = 0;
        if (const uint32_t game = Memory::Read32(kGameInputRecord + 4); game != lastGameButtons) {
            lastGameButtons = game;
            RT_LOGF(RT_TAG_HLE, "PAD: game input port 0 = 0x%08X\n", game);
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
    } else if (status[0].err == PAD_ERR_NONE || status[0].err == PAD_ERR_NO_CONTROLLER) {
        ApplyMouseLayer(status[0]);
    }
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
    // Log port 0's guest entry, read back from guest memory, whenever buttons, sticks or triggers change (the
    // err / analog A / B bytes are left out so an idle controller does not log every frame).
    static uint8_t last[8] = {};
    uint8_t now[8];
    for (uint32_t b = 0; b < 8; ++b) now[b] = Memory::Read8(statusArray + b);
    if (std::memcmp(now, last, sizeof(now)) != 0) {
        std::memcpy(last, now, sizeof(now));
        char bytes[3 * kGuestPadStatusSize + 1] = {};
        for (uint32_t b = 0; b < kGuestPadStatusSize; ++b) {
            std::snprintf(bytes + 3 * b, 4, "%02X ", Memory::Read8(statusArray + b));
        }
        RT_LOGF(RT_TAG_HLE, "PAD: PADRead port 0 at 0x%08X = %s\n", statusArray, bytes);
    }
    return motorBits;
}
PPC_NATIVE_OVERRIDE(80205D7C, PAD__Read_HLE, uint32_t, (uint32_t statusArray), (statusArray));

// void PADControlMotor(s32 chan, u32 command)
extern "C" void PAD__ControlMotor_HLE(uint32_t chan, uint32_t command)
{
    if (chan >= PAD_CHANMAX) return;
    if (!g_rumbleEnabled.load(std::memory_order_relaxed) && command == PAD_MOTOR_RUMBLE) command = PAD_MOTOR_STOP;
    PADControlMotor(chan, command);
}
PPC_NATIVE_OVERRIDE_VOID(8020607C, PAD__ControlMotor_HLE, (uint32_t chan, uint32_t command), (chan, command));

extern "C" uint32_t PAD__Reset_HLE(uint32_t mask)
{
    return PADReset(mask) ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(80205A08, PAD__Reset_HLE, uint32_t, (uint32_t mask), (mask));

extern "C" uint32_t PAD__Recalibrate_HLE(uint32_t mask)
{
    return PADRecalibrate(mask) ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(80205B18, PAD__Recalibrate_HLE, uint32_t, (uint32_t mask), (mask));
