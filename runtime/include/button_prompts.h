#pragma once

#include "input_mapping.h"
#include "pad_mapping.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Button icons: which picture stands for which key, mouse button or gamepad button, and the game's own button prompts
// (the Command Chart glyphs, the C stick and Z glyphs of Treasure's character viewer, and the Secret Attack clash)
// redrawn with the icons of what is bound to each GameCube button. The icons are one sheet, button_icons/ beside the
// executable (runtime/assets/button_icons in the source tree, drawn by tools/button-icons/gen.cs); no game art is
// shipped. A clash label keeps the word of the game's texture; its button ring is drawn anew around the shape of the
// button shown.
//
// The prompts follow port 1 (or the first port something is plugged into) and change while the game runs: with every
// binding, and between keyboard and gamepad with the device used last. A GameCube controller with its own layout keeps
// the game's art. [video] button_prompts fixes one kind; keyboard_prompts = false turns all of it off.
namespace ButtonPrompts {

enum class Device : uint8_t { Keyboard, Gamepad };

struct Icon {
    uint16_t cell = 0;  // place in the sheet
    uint16_t mask = 0;  // place of its one-colour symbol
    uint16_t cutout = 0;  // place of the outline of its button, shared by all icons of that shape
};
constexpr uint32_t kCell = 48;
constexpr uint32_t kColumns = 32;

// After aurora_initialize.
void Initialize();

// Called wherever the runtime gives aurora a non-palette GXTexObj: remembers the clash labels when they load.
void NoteTexture(const void* data, uint32_t width, uint32_t height, uint32_t format);

// A device of this port was used.
void NoteUse(uint32_t port, Device device);
// Once per PADRead: redraws the prompts when the bindings, the device or the setting changed.
void Update();

// The [video] button_prompts value: auto, keyboard, xbox, playstation, switch, steam, gamecube.
std::string Setting();
void SetSetting(const std::string& value);

// For the F10 page. Sheet() is empty when the icons are missing.
std::span<const uint8_t> Sheet(uint32_t& width, uint32_t& height);
const Icon* Find(std::string_view name);
std::string IconName(InputMapping::HostInput input);
std::string IconName(std::string_view style, PadMapping::PadInput input);
std::string GameCubeIconName(InputMapping::Control control);

} // namespace ButtonPrompts
