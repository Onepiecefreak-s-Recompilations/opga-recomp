#pragma once

// The mod save store (docs/mod-system-design.md 13; docs/mod-system-phase4.md G14 and step 5): what the mods keep of a
// save that the memory card may not hold. The card's GCI stays a plain vanilla save (Dolphin and real hardware read
// it); the store sits beside the card folder, one folder per card slot and save file:
//
//   <user data>/USA/ModSaves/Card A/<gci stem>/store.toml      [format] version = 1; [card] sum, size: the stamp of the
//                                                              card copy the store belongs to (the "GANB" checksum word
//                                                              of the written data, file data +0x2044, and the record's
//                                                              size word +0x2050); [mods] files = the mod files written
//   <user data>/USA/ModSaves/Card A/<gci stem>/ids.toml        a copy of the installation's id map (USA/ModSaves/ids.toml,
//                                                              G11) as it was at the write
//   <user data>/USA/ModSaves/Card A/<gci stem>/<mod-id>.toml   [format]; [card] sum (the stamp this file was written
//                                                              with); [entries."<mod>:<name>"] registry = "character" |
//                                                              "support" | "stage" and the entry's rows of the extended
//                                                              record in hex (results 0x48 and progress 0x34 bytes for a
//                                                              character, support 0x10, stage 4, in the record's own
//                                                              layout: vault entities/save-record); [costumes] owned
//                                                              state by costume string id (the API only, phase 6 fills
//                                                              it); [save] the mod's opga.save keys; [[sanitised]] the
//                                                              record fields the sanitiser gave a vanilla value in the
//                                                              card copy (mods/sanitiser.h): field, row, index, value (the
//                                                              entry's string id) and fallback (the value on the card)
//
// <gci stem> is the GCI's file name without ".gci" (aurora's gci_filename: "AF-GOQE-ONE PIECE_GRAND ADVENTURE").
// Nothing is ever written into "Card A/" itself. TOML, not the design's JSON (decision Q1).
//
// Life of a save:
//   - Snapshot: when a card task copies the record (CreateSaveBuffer 80076554, the moment the card copy is made), the
//     extended record's rows of every entry of a mod that is on, with each mod's opga.save values and costume states,
//     become the pending snapshot. A newer card task replaces it.
//   - Commit: a successful CARDWrite of slot A (the card bridge's observer) writes the pending snapshot into the
//     folder of the written file: every <mod>.toml first (<file>.tmp, then all renames), ids.toml, store.toml last, so
//     an interrupted commit leaves the old files. A failed write drops the snapshot and writes nothing. A commit
//     writes only when a mod that is on has something to keep: with no mods no ModSaves file is written.
//   - Files of a mod that is off or missing are kept as they are, never rewritten or deleted, and not loaded (a
//     report note); re-adding the mod loads them again. An entry a mod no longer declares keeps its section.
//   - Load: after the game loads a record from card data (LoadSave 8007621C / LoadSaveKeepSound 800763B8,
//     record.loaded), the image of the slot the last card read or write was on gives the extended record its rows and
//     the mods their values.
//   - A store.toml or mod file of a newer format, or one that does not parse, makes the folder read-only: it is
//     loaded as far as it can be and never written (a report error).
//   - Card B is read-only: slot B is never saved (vault entities/memory-card-dialogs, RQ5); its store is only read.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

namespace mods::save_store {

inline constexpr int kFormatVersion = 1;
inline constexpr const char* kStoreFileName = "store.toml";
inline constexpr const char* kIdMapCopyName = "ids.toml";
// The card file data (the GCI without its 0x40-byte directory entry): "GANB" at +0x2040, the checksum word +0x2044, the
// record (its size word first) at +0x2050 (vault entities/save-record "On the memory card").
inline constexpr uint32_t kDataGanb = 0x2040u;
inline constexpr uint32_t kDataSum = 0x2044u;
inline constexpr uint32_t kDataRecordSize = 0x2050u;

// An opga.save value.
using Value = std::variant<bool, double, std::string>;

// A record field the sanitiser rewrote in the card copy (mods/sanitiser.h): the card holds `fallback`, the save holds
// the entry `value`.
struct SanitisedField {
    std::string field;     // the [[record_field]] name ("adventure.crew")
    uint32_t row = 0;
    uint32_t index = 0;
    std::string value;     // the entry's string id ("registry-probe:probe")
    uint32_t fallback = 0;
    friend bool operator==(const SanitisedField&, const SanitisedField&) = default;
};

// One entry's rows of the extended record, by block name ("results", "progress", "support", "stage").
struct EntryData {
    std::string registry;  // "character", "support", "stage"
    std::map<std::string, std::vector<uint8_t>> blocks;
    friend bool operator==(const EntryData&, const EntryData&) = default;
};

// What one mod keeps of a save.
struct ModData {
    std::map<std::string, EntryData> entries;  // by string id ("registry-probe:probe")
    std::map<std::string, bool> costumes;      // owned state by costume string id
    std::map<std::string, Value> save;         // opga.save
    std::vector<SanitisedField> sanitised;     // the fields of this mod's entries the card holds a fallback in
    std::optional<uint32_t> cardSum;           // the stamp the file was written with
    bool Empty() const { return entries.empty() && costumes.empty() && save.empty() && sanitised.empty(); }
};

// The card copy a store belongs to.
struct Stamp {
    uint32_t sum = 0;   // the "GANB" checksum word (13 x the byte sum of the 0x23F0 bytes)
    uint32_t size = 0;  // the record's size word (0x2218)
    friend bool operator==(const Stamp&, const Stamp&) = default;
};

// One store folder as read.
struct Image {
    std::map<std::string, ModData> mods;  // every <mod>.toml, by mod id
    std::optional<Stamp> stamp;           // store.toml's
    bool exists = false;                  // a store.toml was read
    bool readOnly = false;                // a newer format or a file that does not parse: never written
    std::vector<std::string> problems;    // why it is read-only, or what could not be read
};

// <userData>/USA/ModSaves/Card A|B/<stem>.
std::filesystem::path Folder(const std::filesystem::path& userData, int slot, const std::string& stem);

// The text of a mod file and of store.toml (LF, canonical), and their parse. A parse error or a newer format is false
// with `error`; `newer` says which.
std::string RenderMod(const std::string& modId, const ModData& data);
std::string RenderStore(const Stamp& stamp, const std::vector<std::string>& files);
bool ParseMod(const std::string& text, ModData& out, std::string& error, bool& newer);
bool ParseStore(const std::string& text, Stamp& out, std::string& error, bool& newer);

// Reads a folder (a missing folder is an empty image).
Image Read(const std::filesystem::path& folder);

struct CommitOptions {
    bool failBeforeRename = false;  // tests: stop after the .tmp files (an interrupted commit)
};
// Writes the files of the mods in `write` (from `image`), `idMapText` as ids.toml when given, and store.toml last.
bool Commit(const std::filesystem::path& folder, const Image& image, const Stamp& stamp,
            const std::vector<std::string>& write, const std::optional<std::string>& idMapText,
            const CommitOptions& options, std::string& error);

// A card file event of the card bridge (hle/card_bridge.h), for the game's file on a slot.
struct CardEvent {
    int chan = 0;               // 0 = slot A, 1 = slot B
    std::string stem;           // the GCI file name without ".gci"
    const uint8_t* data = nullptr;
    uint32_t length = 0;
    uint32_t offset = 0;
    int32_t result = 0;         // CARD_RESULT_*: 0 = READY
};

// The live store of this start (mods::Boot configures it). Thread-safe.
class Store {
public:
    using Sink = std::function<void(const std::string&)>;
    // `userData` empty: no store (every call does nothing but keep the live values). `modsOn`: the folder mods that are
    // on, in load order. `idMapFile`: the installation's map (its copy goes with each commit).
    void Configure(std::filesystem::path userData, std::vector<std::string> modsOn, std::filesystem::path idMapFile);
    void SetSinks(Sink log, Sink note, Sink error);
    bool Enabled() const;
    const std::vector<std::string>& ModsOn() const { return modsOn_; }

    // The pending snapshot: the extended record's entries by mod (mods that are on); the live values are added here.
    void Snapshot(std::map<std::string, ModData> entries);
    bool HasPending() const;

    void CardRead(const CardEvent& event);
    // A write of slot A with a pending snapshot commits it (READY) or drops it (any other result).
    void CardWrite(const CardEvent& event);

    // The image the last card read or write belongs to (read from disk on first use, or the last commit), for
    // record.loaded; nullptr when no card file was read or written yet, or without a store. For slot A the live values
    // of the mods that are on become the image's; files of mods that are off are noted once per folder.
    const Image* Loaded();
    std::string LoadedFolderName() const;  // "Card A/<stem>" or ""
    // The GANB checksum word of the card copy the last read or write covered, when it covered it.
    std::optional<uint32_t> LoadedSum() const;

    // opga.save (per mod): nullopt for a key the mod does not have.
    std::optional<Value> Get(const std::string& mod, const std::string& key) const;
    void Set(const std::string& mod, const std::string& key, std::optional<Value> value);
    std::vector<std::string> Keys(const std::string& mod) const;
    // Costume owned state by costume string id (the API of phase 4; the costume registry is phase 6's).
    std::optional<bool> CostumeOwned(const std::string& mod, const std::string& costume) const;
    void SetCostumeOwned(const std::string& mod, const std::string& costume, bool owned);

    // Tests.
    void Reset();
    CommitOptions& TestCommitOptions() { return commitOptions_; }
    size_t Commits() const { return commits_; }

private:
    struct Source {
        int chan = -1;
        std::string stem;
        std::optional<uint32_t> sum;
    };
    struct Values {
        std::map<std::string, Value> save;
        std::map<std::string, bool> costumes;
    };
    Image& ImageOf(int chan, const std::string& stem);  // read on first use
    void Log(const std::string& line) const;
    void Note(const std::string& line) const;
    void Error(const std::string& line) const;

    mutable std::recursive_mutex mutex_;
    std::filesystem::path userData_;
    std::filesystem::path idMapFile_;
    std::vector<std::string> modsOn_;
    std::map<std::string, Image> images_;  // by "<chan>/<stem>"
    std::set<std::string> noted_;          // folders whose off mods were noted
    std::optional<std::map<std::string, ModData>> pending_;
    Source source_;
    std::map<std::string, Values> values_;  // the live values by mod
    Sink log_, note_, error_;
    CommitOptions commitOptions_;
    size_t commits_ = 0;
};

Store& Live();

}  // namespace mods::save_store
