#pragma once

// Voice sets (mod system phase 6 step 9; docs/mod-system-phase6.md I7, I11; design 12.2.5). A fighter a mod adds with
// content/characters/<name>/character.toml may map the game's voice events to sound cues of the phase 3 sound service
// (mods/sound_service.h):
//
//   [voices]
//   intro = "hello"                          # a cue of the mod ("<id>"), "<mod>:<id>", "vanilla:<name>", or a number
//   win = ["yes", "yay"]                     # a list: one entry at random (the game's rand())
//   attack = "hup"                           # a _status.bin voice slot by name (below) or as slot<n>
//   hurt = "ouch"
//
//   [voices.intro]                           # lines against one opponent (the plan's kinds intro.<opponent>)
//   any = "hello"                            # every other opponent
//   zor = "zoro_line"                        # a vanilla code, a fighter of the mod, or "<mod>:<name>"
//
// `intro = "..."` and `[voices.intro]` are one key in TOML: with opponent lines the general line is `any`.
//
// Event kinds. intro (PickIntroVoice 80098F8C), win (PickWinVoice 80099468) and the 24 voice slots of _status.bin
// (+0x40 + 4 x slot, CharaParam::PickVoiceId 80091F68). The slot names come from the code that plays each slot (Ghidra
// opga, read-only, 2027-01-01, phase 6 RQ9; vault references/moveset-files "_status.bin"):
//
//   0  hurt            CharaDamage::DamageMain 8003EA30: the hit's reaction (attack record +4) is none of 0xA, 0xD, 8
//   1  hurt_0a         DamageMain: reaction 0xA (the blow-away reaction)
//   2  hurt_0d         DamageMain: reaction 0xD
//   3  ringout         CharaAction::RingOutMain 8002BFD0 (8002C2E0), HP left
//   4  ringout_water   RingOutMain (8002C2D0): the surface attribute is water (0x12, 1, 2)
//   5  ko              PlayVoiceEntry5 80095EA0 (SetupSimple 80042224 / 80042250), the fighter's KO flag 0x04000000
//   6  hurt_10         DamageMain: attack record +0xC bit 0x10
//   7  attack          AttackMain (800333F8, PlayVoiceWithOption 800976F8, option 0x1E)
//   8  dash            DashMain (8003160C)
//   9  grab            GrabMain (8002DC00, 8002DDD4)
//   10 item_release    ReleaseHeldItem (8002E6A0 ...)
//   11 item_effect_0b  ApplyItemEffect (8003C2D8)
//   12 item_effect_0c  ApplyItemEffect (8003BE48 ...)
//   13 blown_away      BlowFlightStep (80038B7C)
//   14 jump            JumpMain (8002F63C)
//   16 idle            StandMain (800311BC, PlayVoiceWithOption; the long idle)
//   17 item_use        HeldItemUseMain (8002B0E0)
//   18 item_effect_12  ApplyItemEffect (8003C12C, 8003C1FC)
//   19 support         CharaScene::SetupSupport (80042EF4)
//   20 support_ride    SetupSupport (80042EA8): a ride support
//   15, 21, 22, 23     no constant call site; slot15, slot21 ... (PlayItemEffect 8003E760 passes a computed slot)
//
// Every slot is also slot<n> (decimal or 0x hex). `continue` (PickContinueVoice 80098EBC) is read but not played in
// phase 6 (no wrap); it is a warning.
//
// Cue values. A string is a cue id of the sound service ("<id>" the mod's own cue, "<mod>:<id>", "vanilla:<name>" a disc
// stream by the bgm namespace); a number 0-0xFFFE is a sound id as the game plays it. A cue's id as played is its stream
// id (a file or stream cue; 0x8000 + i oga_bgm.afs, 0xA000 + i eventeng.afs) or its game_sound id. The ids are resolved
// on the first line the fighter plays (file cues get their stream id when the DVD layer composes the archive).
//
// The offset (I7). PlayVoice 80097834, PlayVoiceWithOption 800976F8 and DamageMain 8003EA30 add
// BattleData::GetCharaSoundIdOffset 800AD41C(+0xC, +0x1C) to PickVoiceId's answer (8009787C, 80097738, 8003F668); the
// KO voice PlayVoiceEntry5 80095EA0 does not (80095EF0). The slot pick answers a cue's id minus the offset the caller
// adds (Compensate), so the caller plays the cue's own id. The line pickers' answer goes to BattleSound::PlayVoiceStream
// 800A7154 as it is (SetPhase 80021B90, 80021C5C, 80021D84), no offset.
//
// Problems of [voices] are warnings of the mod; the key is dropped and the game's line plays.

#include "mods/loader.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::voices {

inline constexpr uint32_t kSlotCount = 24;
inline constexpr uint32_t kNone = 0xFFFF;  // PickVoiceId / the pickers: no line

// The slot's name ("attack"), or "slot15" for the slots without a name.
std::string SlotName(uint32_t slot);
// A slot by name or slot<n>; nullopt for anything else.
std::optional<uint32_t> SlotOf(std::string_view name);

enum class Line : uint8_t { Intro, Win };
const char* LineName(Line line);  // "intro", "win"

// One value as written: a cue text, or a sound id (number >= 0).
struct Entry {
    std::string text;
    int64_t number = -1;
};
std::string Describe(const Entry& entry);  // the cue text, or "0x830F"

struct Choice {
    std::vector<Entry> entries;  // one at random when several
    int line = 0;
    bool Empty() const { return entries.empty(); }
};

struct LineSet {
    Choice any;
    std::map<std::string, Choice> against;  // opponent string id ("vanilla:zor", "<mod>:<name>") -> lines
};

struct VoiceSet {
    std::string mod;
    std::string fighter;  // the fighter's string id
    uint32_t id = 0;
    std::string shown;    // "content/characters/v/character.toml"
    std::array<Choice, kSlotCount> slots{};
    LineSet intro, win;

    size_t Count() const;  // keys that hold lines
};

// Whether a character string id exists (the opponent keys); "vanilla:zor", "<mod>:<name>".
using KnownFighter = std::function<bool(const std::string& stringId)>;

// The [voices] table of a character.toml's text; nullopt when it has none (or the text does not parse: registry
// CollectContent has reported that). Problems are warnings of `mod` in `report`.
std::optional<VoiceSet> ParseVoices(std::string_view text, const std::string& shown, const std::string& mod,
                                    const std::string& fighter, uint32_t id, const KnownFighter& known,
                                    std::vector<ReportLine>& report);

// What a pick asks: a line against opponents (their string ids, the opponent's own first, then its base's), or a slot.
struct Ask {
    bool line = false;
    Line which = Line::Intro;
    uint32_t slot = 0;
    std::vector<std::string> opponents;
};
// The set's choice for the ask, or nullptr (the game's line).
const Choice* Find(const VoiceSet& set, const Ask& ask);

// A cue text -> the id as played, or nullopt with `why`.
using CueResolver = std::function<std::optional<uint32_t>(const std::string& mod, std::string_view text, std::string* why)>;
std::optional<uint32_t> Resolve(const Entry& entry, const std::string& mod, const CueResolver& resolver, std::string* why);

// The id PickVoiceId answers so that the caller, which adds `offset`, plays `heard` (kNone stays kNone).
inline uint32_t Compensate(uint32_t heard, uint32_t offset) {
    return (heard & 0xFFFFu) == kNone ? kNone : ((heard - offset) & 0xFFFFu);
}
// The id a caller plays for PickVoiceId's `raw` answer (kNone stays kNone).
inline uint32_t Heard(uint32_t raw, uint32_t offset) {
    return (raw & 0xFFFFu) == kNone ? kNone : ((raw + offset) & 0xFFFFu);
}

// The callers of PickVoiceId 80091F68, by their return address (the bl + 4).
enum class Caller : uint8_t { PlayVoice, PlayVoiceWithOption, DamageMain, KoVoice, Other };
inline constexpr uint32_t kPlayVoiceReturn = 0x80097864;        // PlayVoice 80097834, bl 80097860
inline constexpr uint32_t kPlayVoiceOptionReturn = 0x80097720;  // PlayVoiceWithOption 800976F8, bl 8009771C
inline constexpr uint32_t kDamageMainReturn = 0x8003F650;       // CharaDamage::DamageMain 8003EA30, bl 8003F64C
inline constexpr uint32_t kKoVoiceReturn = 0x80095EF4;          // PlayVoiceEntry5 80095EA0, bl 80095EF0 (slot 5, no offset)
inline Caller CallerOf(uint32_t returnAddress) {
    switch (returnAddress) {
    case kPlayVoiceReturn: return Caller::PlayVoice;
    case kPlayVoiceOptionReturn: return Caller::PlayVoiceWithOption;
    case kDamageMainReturn: return Caller::DamageMain;
    case kKoVoiceReturn: return Caller::KoVoice;
    default: return Caller::Other;
    }
}
// "PlayVoice", "PlayVoiceWithOption", "DamageMain", "PlayVoiceEntry5", "other"
inline const char* CallerName(Caller caller) {
    switch (caller) {
    case Caller::PlayVoice: return "PlayVoice";
    case Caller::PlayVoiceWithOption: return "PlayVoiceWithOption";
    case Caller::DamageMain: return "DamageMain";
    case Caller::KoVoice: return "PlayVoiceEntry5";
    case Caller::Other: break;
    }
    return "other";
}
// PlayVoice, PlayVoiceWithOption and DamageMain add GetCharaSoundIdOffset to the answer.
inline bool AddsOffset(Caller caller) {
    return caller == Caller::PlayVoice || caller == Caller::PlayVoiceWithOption || caller == Caller::DamageMain;
}

// The voice sets of the added fighters.
struct Source {
    uint32_t id = 0;
    std::string fighter;  // string id
    std::string mod;
    std::filesystem::path file;  // the character.toml
    std::string shown;
};
struct Plan {
    std::map<uint32_t, VoiceSet> sets;  // by character id
    const VoiceSet* For(uint32_t id) const;
};
Plan BuildPlan(const std::vector<Source>& sources, const KnownFighter& known, std::vector<ReportLine>& report);

Plan& Live();

}  // namespace mods::voices
