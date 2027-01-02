#pragma once

#include <aurora/aurora.h>
#include <aurora/event.h>

#include <string>

namespace settings_overlay {
// Apply persistent controller settings once Aurora has discovered host devices.
void InitializeRuntimeSettings() noexcept;
// Draw the F10 settings bar before each Aurora present.
void HandleEvents(const AuroraEvent* events) noexcept;
void Draw() noexcept;
bool StartupScreenVisible() noexcept;
// A run without a window (--headless): the startup screen, which nobody sees, does not hold the input (P247).
void SetHeadless(bool headless) noexcept;
void NotifyStrapInputAccepted() noexcept;
void AdvancePresentedFrame() noexcept;
// Put host controllers back to a neutral state before the process ends.
void ReleaseControllers() noexcept;

// For OPGA_INPUT_SCRIPT (hle/opga/pad.cpp): the controls of the F10 bar by name, so a test can click them wherever they
// are. "menu.controls"; on that page "port.<1-4>" and "port.keyboard" (combos) with "choice.<n>" inside an open combo
// (0 = none), "icons", "device" (what the table maps), "camera", "defaults", and "bind.<control>.<slot>" with the names
// of [keyboard] in Config.toml; "menu.mods" and the items of the Mods page (mods_page.h). Reveal scrolls it into view;
// Position gives its middle once it was drawn.
void RevealTestItem(const char* name);
bool TestItemPosition(const char* name, float& x, float& y);
// Names the last ImGui item for a script (nothing unless OPGA_INPUT_SCRIPT is set). For the pages drawn in other files.
void MarkTestItem(const std::string& name);
} // namespace settings_overlay
