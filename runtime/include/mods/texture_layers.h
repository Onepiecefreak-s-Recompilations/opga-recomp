#pragma once

// The textures/ layers of the user mods (docs/mod-system-phase1.md step 3, decision D5). main.cpp calls
// LoadTextureLayers once aurora_initialize succeeded: every enabled user mod with a textures/ folder is registered with
// aurora::texture::load_replacement_directory(<mod>/textures, {.priority = -1000 + load index}), so a later mod wins
// over an earlier one, and the user's own texture_replacements folder (priority 0) and the bundled button prompts
// (-1, button_prompts.cpp) stay above every mod. This does not depend on [video] texture_replacements, which is the
// switch for the user's folder only: aurora's lookup consults every registered source key whatever that switch says
// (texture_replacement.cpp find_source_replacement: s_sourceEntryCount). The texture count per mod goes to the report
// (mods::RecordTextureLayers). ReleaseTextureLayers unregisters the groups; main.cpp calls it before aurora_shutdown,
// only when aurora started.

namespace mods {

void LoadTextureLayers();
void ReleaseTextureLayers();

}  // namespace mods
