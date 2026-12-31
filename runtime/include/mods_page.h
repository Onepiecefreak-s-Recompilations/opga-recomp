#pragma once

// The Mods page of the F10 top bar (runtime/src/mods_page.cpp; docs/mod-system-phase1.md step 4). The settings overlay
// calls Draw inside its "Mods" menu.
//
// What it shows comes from mods::BootReport() (the mods discovered at the start, their state and reason, the set hash,
// the mods folder and the report file) and from Config.toml as it was read at the start ([mods] enabled, [mods]
// disabled, the [mods.<id>] options). What it changes goes to Config.toml through RuntimeConfigFile::WriteSetting and
// applies at the next start ("Restart to apply changes"), except a bundled option with an `apply` function
// (model-outline's switch, which is also on F10 > Graphics):
//   - a bundled mod's checkbox: [mods] disabled, the other entries of the list (unknown ids included) kept in order;
//   - a bundled mod's option: [mods.<id>] <key>;
//   - a user mod's checkbox: [mods] enabled, a newly enabled mod at the end; Up and Down swap it with its neighbour in
//     that list. A mod in error cannot be enabled.
//   - a user mod's option (phase 3 step 6, mods/options.h): drawn under the row of a mod that is on (the live store
//     holds those), disabled while its checkbox is off; a checkbox (bool), a slider on the step grid (int), a combo
//     (choice) or a text field (string), with the description as the tooltip. The value goes into the live store, so
//     a script reads it at its next call, and to [mods.<id>] <key>: a checkbox and a combo at once, a slider and a text
//     field when the edit ends. It needs no restart.
//
// Test items (settings_overlay.h, OPGA_INPUT_SCRIPT): "menu.mods" (the menu, settings_overlay.cpp),
// "mods.bundled.<id>" (a bundled mod's checkbox), "mods.bundled.<id>.<key>" (its options), "mods.user.<id>.enabled",
// "mods.user.<id>.up", "mods.user.<id>.down", "mods.user.<id>.option.<key>" (a user mod's option control; a choice's
// entries in its open combo are "mods.user.<id>.option.<key>.<value>"), "mods.open_folder", "mods.open_report".

namespace mods_page {

// The page's content; inside an open ImGui menu.
void Draw();

// Whether the page changed Config.toml this session (what the "Restart to apply changes" line says).
bool Changed();

}  // namespace mods_page
