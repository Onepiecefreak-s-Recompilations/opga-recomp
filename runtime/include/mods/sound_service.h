#pragma once

// The sound service (docs/mod-system-design.md 11.2; docs/mod-system-phase3.md F12 and step 10): sound cues, their ADX,
// the cue registry, and playing a cue from the frame point.
//
// Cues: every <mod>/content/sounds/*.toml of a user mod that is on, in file-name order:
//
//   [[cue]]
//   id     = "chime"            # [a-z0-9_.-]+; the cue's id is "<mod>:<id>" ("sound-menu:chime")
//   kind   = "effect"           # "music" (stereo, oga_bgm.afs), "effect" or "voice" (mono, eventeng.afs)
//   file   = "chime.wav"        # a WAV next to the .toml (16-bit PCM, any rate, mono or stereo; adx_encoder.h)
//   volume = 0.8                # file cues: a gain at encode time, 0.0-4.0 (default 1.0)
//   loop   = true               # file cues: the ADX loops (default false); loop_start / loop_end in seconds (optional)
//   # instead of `file`, exactly one of:
//   stream     = "vanilla:bgm_tours"  # a stream of the disc (0x8000-0xBFFF, or a name of the bgm id namespace)
//   game_sound = 0x003D               # a MusyX game sound id (below 0x4000); plays only while its group is loaded
//
// A bad cue is a report error and is dropped; a second cue with the same id in one mod is an error (the first stays).
//
// Encoding (Prepare, at boot after the set cache): a file cue's WAV is resampled to 48,000 Hz, made stereo (music) or
// mono (effect, voice), scaled by `volume` and encoded (adx_encoder.h) to
// Cache/mods/<set-hash>/sounds/<mod>/<id>.adx with a stamp (<id>.stamp: encoder version, the WAV's size and time, the
// cue's fields, the ADX's size and FNV-1a 64); a stamp that matches keeps the file. Without a set folder (the cache
// cannot be written) the cue is dropped with a warning.
//
// The archives: the DVD layer's AFS composer (mods/afs_writer.h) appends each encoded cue to its archive as an
// AfsExtraFile (AfsFiles), after the mod's own files/<archive>/ files, and gives the entries back (Resolve): each cue
// gets its entry index and stream id (0x8000 + index in oga_bgm.afs, 0xA000 + index in eventeng.afs). A cue whose
// archive was not composed (refused) has no stream id and does not play.
//
// Lookup (Find): "<mod>:<id>" any mod's cue; "<id>" the caller's own cue; "vanilla:<name>" a disc stream by the bgm id
// namespace (VanillaNames). The report's "Sounds" section lists every cue with its source, archive, index and stream id.
//
// Playing (Play, on the game fiber at the frame point; mods/script_api.h's action queue calls it): music
// LsStream::Play(id, 2, -1) 80232FC0; effect and voice streams Sound::Play(handle, id) 80231A20, which tries
// LsStream::Play(id, 1, -1) first; game sounds Sound::Play, which starts the MusyX FX when the group is loaded (vault
// references/musyx-banks "Sound::Play contract"). A call that finds no free slot (80232FC0 returns 0, 80231A20 returns
// 0) is "busy" and is logged. The guest calls are behind SetPlayer, so the registry is pure C++ (tests).

#include "mods/afs_writer.h"
#include "mods/report.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::sound {

inline constexpr const char* kSoundsFolder = "content/sounds";
inline constexpr uint32_t kSoundCacheVersion = 1;

enum class Kind { Music, Effect, Voice };
enum class Source { File, Stream, GameSound };

const char* KindName(Kind kind);
const char* SourceName(Source source);

struct Cue {
    std::string mod;
    std::string name;   // the id inside the mod
    Kind kind = Kind::Effect;
    Source source = Source::File;
    std::string where;  // "content/sounds/menu.toml"
    // Source::File
    std::filesystem::path file;
    double volume = 1.0;
    bool loop = false;
    double loopStart = 0.0, loopEnd = 0.0;  // seconds; loopEnd 0: the end
    // Source::Stream: the stream id; Source::File: the appended entry's once Resolve ran (0 before / when refused)
    uint32_t stream = 0;
    uint32_t gameSound = 0;  // Source::GameSound
    // Source::File, after Prepare
    std::filesystem::path adx;
    std::string archive;    // "oga_bgm.afs" (music) or "eventeng.afs"
    std::string entryName;  // the name in the archive's name table
    uint64_t adxBytes = 0;
    uint32_t samples = 0;   // at 48,000 Hz
    bool cached = false;    // the stamp matched: the ADX was not encoded again
    int64_t index = -1;     // the archive entry, after Resolve

    std::string Id() const { return mod + ":" + name; }
    uint16_t Channels() const { return kind == Kind::Music ? 2 : 1; }
};

// The cues of one mod (`modPath`/content/sounds/*.toml); errors and warnings go to `report`.
std::vector<Cue> CollectCues(const std::filesystem::path& modPath, const std::string& mod,
                             std::vector<ReportLine>& report);

// The name of `cue` in its archive's name table: "<id>.adx" when it fits 31 printable characters, else a hash.
std::string EntryName(const Cue& cue);

// What Play did.
struct PlayResult {
    enum class State { Playing, Busy, Failed } state = State::Failed;
    uint32_t slot = 0;   // the LsStream slot's work pointer (streams), or 0
    int32_t slotIndex = -1;
    uint32_t voice = 0;  // a MusyX voice (game sounds)
    std::string why;
};

// The guest side of Play: (function address, r3.., the returned r3) on the game fiber; set by the runtime.
struct Player {
    // LsStream::Play(id, channels, rate) 80232FC0: the slot pointer or 0.
    std::function<uint32_t(uint32_t id, uint32_t channels, int32_t rate)> lsStreamPlay;
    // Sound::Play(handle, id) 80231A20: 1 or 0, and the handle words {id, slot, voice}.
    std::function<uint32_t(uint32_t id, uint32_t handle[3])> soundPlay;
    // The slot index of a slot pointer (the LsStream manager's +0xC0 table), or -1.
    std::function<int32_t(uint32_t slot)> slotIndex;
};

class Registry {
public:
    // The cues of the mods that are on (load order); ids repeated across files of one mod are errors.
    void Load(std::vector<Cue> cues, std::vector<ReportLine>& report);
    // Encodes the file cues into `setDirectory`/sounds/<mod>/ (empty: file cues are dropped with a warning).
    void Prepare(const std::filesystem::path& setDirectory, std::vector<ReportLine>& report);
    // The encoded cues each mod appends to `archive` ("oga_bgm.afs"), by mod id; the archives with any.
    std::vector<AfsExtraFile> AfsFiles(const std::string& archive, const std::string& mod) const;
    std::vector<std::string> Archives() const;
    // The entries the composer gave back: each file cue gets its index and stream id.
    void Resolve(const std::vector<ArchiveEntry>& entries);

    // The cue `text` names for `caller` (see above); nullptr and `why` when none. "vanilla:<name>" gives a cue made on
    // the fly (kind music for 0x8000-0x9FFF, voice otherwise), kept by the registry.
    const Cue* Find(const std::string& caller, std::string_view text, std::string* why) const;
    // A music stream id for stage.music: the cue's stream, when it is a music cue with one.
    std::optional<uint32_t> MusicStream(const std::string& caller, std::string_view text, std::string* why) const;

    // Plays `cue` through the player (the game fiber; the frame point).
    PlayResult Play(const Cue& cue) const;

    const std::vector<Cue>& All() const { return cues_; }
    std::vector<SoundRow> Rows() const;  // the report's "Sounds" rows (mods/report.h)
    void Clear();

    // "vanilla:<name>" -> stream id (the bgm namespace of the table schemas); unset: no vanilla names.
    void SetVanillaNames(std::function<std::optional<uint32_t>(std::string_view name)> lookup) {
        vanilla_ = std::move(lookup);
    }
    void SetPlayer(Player player) { player_ = std::move(player); }

private:
    std::vector<Cue> cues_;
    mutable std::map<std::string, Cue> vanillaCues_;
    std::function<std::optional<uint32_t>(std::string_view)> vanilla_;
    Player player_;
};

Registry& Live();

// The runtime's player (mods/sound_play.cpp): the guest calls through the current guest call's context.
void InstallGuestPlayer();

// The kind of a stream id that a mod's cue owns (the audio categories of the mixer; any thread): nullopt when no cue
// owns it. Written by Resolve before the game plays a stream.
std::optional<Kind> StreamKind(uint16_t id);

}  // namespace mods::sound
