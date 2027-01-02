// OPGA_PAD_SCRIPT's anchor (hle/opga/pad.cpp, tests only): presses written "+seconds:BUTTON:duration" count from the
// moment SetScriptAnchor is first called instead of from the first PADRead. The direct test entry (OPGA_TEST_ENTER,
// mods/test_entry.h) calls it when its scene is up (the fight running, a menu scene started), so a pad route that starts
// there does not depend on how long the boot and the loads took. Times written "+<n>f" count game frames (PADReads) from
// the anchor instead of seconds, so they meet the same fight frame however fast the host runs the game (P247).
#pragma once

namespace OpgaPad {

// Sets the anchor to the script clock's current time and PADRead count; later calls do nothing. Logs "PAD: script anchor
// at <s> s (PADRead <n>)".
void SetScriptAnchor();

}  // namespace OpgaPad
