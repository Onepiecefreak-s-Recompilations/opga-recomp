#pragma once

// Group stage of Appendix A.13: stages (vault: entities/battle-flow-and-hud "Music" and "Where the track is handed
// on"). Phase 3 step 8.
//
//   stage.music  filter  the track Battle::StartStageBgm 8004E428 starts. StartStageBgm picks it (an adventure
//                        encounter's track, a battle type's, or the stage table's, tables.toml stage.music, which the
//                        game reads through its copy in mod RAM and the table schema stage.music edits there) and hands it on as r4 of BattleSound::PlayStream 800A7364(entry = battle work
//                        +0x41C, track); PlayStream only queues it (entry +0x14), and BattleSound::Update 800A7CDC plays
//                        it with LsStream::Play(track, 2, -1) at 800A85B8. So the point is a wrap of StartStageBgm that
//                        sets a scope flag and a wrap of PlayStream that filters r4 while the flag is set; PlayStream's
//                        other callers (Battle::PlayBgm 80052534, the secret attack 8004D148) are not filtered.
//
//                        StartStageBgm then stores the game's own track at battle work +0x490 ("already playing") and
//                        skips a site whose track +0x490 holds. The point leaves +0x490 alone, so the next round's call
//                        (StepRestartRoundFade 8004D64C) matches the game's pick again and the filtered track keeps
//                        playing; the filter runs only when the game starts a track (not at every round).
//
//                        The value is the stream id: 0x8000 + the oga_bgm.afs entry (bgm_tours is 0x80BF). Scripts may
//                        return 0x8000-0x9FFF (two-channel streams of oga_bgm.afs; 0xA000+ are eventeng.afs clips),
//                        or a sound cue id (phase 3 step 10, mods/sound_service.h): "<id>" of the script's mod,
//                        "<mod>:<id>" or "vanilla:<bgm name>", a music cue with an oga_bgm.afs stream (SetCueResolver).
//
// Script binding: stage.music (filter, integer track), fields type and stage (battle parameter +4 / +0x10).

#include "mods/hook_hub.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace mods::points::stage {

struct Music {
    int32_t type;   // battle parameter +4
    int32_t stage;  // battle parameter +0x10
};

extern FilterPoint<Music, uint32_t> music;  // "stage.music"

// A cue id a script returns from stage.music -> its stream id, or nullopt with `why` (the script's error). mods::Boot
// sets the sound service's MusicStream; unset, a string result is refused.
using CueResolver = std::function<std::optional<uint32_t>(const std::string& mod, std::string_view text, std::string* why)>;
void SetCueResolver(CueResolver resolver);

namespace detail {
// Tests only: whether StartStageBgm is running (the scope of the filter).
bool InStageBgmForTesting();
}  // namespace detail

}  // namespace mods::points::stage
