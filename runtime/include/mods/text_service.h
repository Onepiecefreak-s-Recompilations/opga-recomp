#pragma once

// The text service (docs/mod-system-design.md 11.1; docs/mod-system-phase3.md F11 and step 9): strings by key from each
// mod's lang/<language>.toml, and pictures of text drawn with the game's own 33-px menu font, served through the
// menu.texture point (mods/points/menu.h) under keys the service owns.
//
//   # <mod>/lang/en.toml (flat keys, or tables whose keys join with '.': [pause] item = "..." is "pause.item")
//   mod_item = "Mod item"
//
// Strings: Get(mod, key) looks in the mod's file of the current language (Language(), "en": the game is NTSC-U English)
// and then in its lang/en.toml; nil (nullopt) when neither has the key. A file that is not TOML is a report error and
// gives no strings; a value that is not a string is a warning and dropped. Phase 3 reads English only, so both steps of
// the fallback read the same file today.
//
// Pictures: Label(owner, text) turns a line of text into a picture: a C4 texture with a texture record in mod RAM
// (mods/mod_ram.h), served as TexMan::Get(0xB, index) for its own index. The letters are cut from the pre-rendered
// words of message group 0xB in guest RAM (the pause menu's labels; vault entities/battle-pause-menu-and-cheats): this
// is the label builder the bundled cheats-menu had (hle/opga/cheats_labels.*, a port of programs/CheatsMenu/glyphs.mjs),
// moved here unchanged, so its labels are the same bytes. Nothing of the game is shipped: the words are read on the
// player's machine, the first time a picture is needed after the font is in RAM (a battle's pause menu).
//   - Only the game's pictures are letter sources (P249): a mod can change the pause menu's words (battle/pause/
//     str_pause.pac_eng eng_str_pausemenu.tpl / eng_str_pausemenu2.tpl through pack.toml op = "pictures" or "replace"),
//     and letters cut from another picture are not the font's (a picture without a part the size of a letter crashed
//     the builder before). A loaded word that is no C4 picture 33 px high, or whose Fingerprint is not the one
//     SourceWords() has for the disc's picture, is left out; the line "[mods] text: the game's menu font read from n of
//     28 words of message group 0xB; left out, their pictures are not the game's (a mod changed them): 0x23 "Command
//     Chart", ..." names them. The game still draws the mod's picture. The builder also leaves out a word whose picture
//     does not split into its letters, and checks its synthesized letters' boxes, so no input reads past its rows.
//   - A text with a letter the font lacks is refused when the picture is asked for, naming the letters (Letters() is
//     the font's set: the letters of the 28 source words plus the drawn w, K, B and ':'). No bundled font (decision 2).
//   - Label caches by (owner, text): the same text gives the same picture.
//   - Record(picture) renders on first use: it reads the font if it is not read yet (0 while group 0xB is not loaded),
//     takes an arena block (owner = the picture's owner, "text: \"<text>\""), writes the record, its image entry, the
//     TPL image header and the texels, and returns the record's address. The palette (16 RGB5A3 words, shared) is one
//     block of the owner "runtime:text".
//
// The record (0x18 bytes, as TexObj::AttachHeader 802CC5F4 writes it; the pause draw reads +0, +0x10, +0x12 and the tag
// +0x14, Ghidra opga, read-only, 2026-12-31): +0 image entry {TPL image header, palette header}, +4 = +8 = 0, +0xC
// format 8 (C4), +0x10 u16 width, +0x12 u16 height 33, +0x14 tag 0 (the plain TEV; 1 would select the swap table).
// The block: record +0, entry +0x18, image header +0x20 (0x24 bytes: u16 height, u16 width, u32 format 8, u32 data,
// wrap 0 / 0, filters 1 / 1, LOD bytes 0, 0, 0, 1), texels +0x60 (32-aligned, 8x8 C4 tiles).
//
// Keys in message group 0xB (TexMan::Get 802CC200 has no bound check; the group is opened with 0xBD records at
// 8015E60C, so indexes from 0x100 are free when a provider serves them):
//   0x100-0x10E   the bundled cheats-menu (it uses 0x100-0x105)
//   0x10F         the pause menu's scripted rows (menu.pause; the draw resolves each row to its item's picture)
//   0x110-0x1FF   the service's pictures, one per picture (Index(picture)); 240 in all
//
// Test switch OPGA_TEST_TEXT_DUMP=<file>: the source words when the font is read, and each picture's texels as written
// to guest memory, appended to <file> (tools/mods-check.mjs compares the cheats labels with the builder as it was
// before the port, in opga_text_service_tests).

#include "mods/loader.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::text {

// ------------------------------------------------------------------------------------------------- the font (pure)

namespace font {

inline constexpr int kHeight = 33;

// One source word: its text (as the image reads), its C4 indices (width * kHeight) and its 16 RGB5A3 palette words.
struct SourceWord {
    std::string text;
    int width = 0;
    std::vector<uint8_t> indices;
    std::vector<uint16_t> palette;
};

// The words glyphs.mjs reads, in its order, by group 0xB message index, with the Fingerprint of the game's picture.
struct SourceSpec {
    uint32_t message;
    const char* text;
    uint64_t fingerprint = 0;
};
const std::vector<SourceSpec>& SourceWords();
// FNV-1a 64 of the word as ReadWord gives it: u16 width big-endian, the width * kHeight C4 indices (one byte each, row
// by row), the 16 palette words big-endian. tools/gxtex.mjs gives the same from the disc's TPL images (P249).
uint64_t Fingerprint(const SourceWord& word);

struct Label {
    int width = 0;            // a multiple of 8
    std::vector<uint8_t> c4;  // GX C4 texels, 8x8 tiles
};

// Palette shared by every label (16 RGB5A3 words): transparent, black in alpha steps, a grey ramp to white.
const std::vector<uint16_t>& Palette();

// The letters a font read from all source words has: those of SourceWords() and the drawn w, K, B and ':' (no space:
// a space is a gap). Sorted.
const std::string& Letters();
// The letters of `text` not in Letters(), each once in the order they appear, as `'T', 'x'`; a byte outside printable
// ASCII is named as its code (`0xC3`). Empty when every letter is there.
std::string MissingLetters(std::string_view text);

// The layout of Render: the first letter at x = 3, kLetterGap px between letters, kSpace px for a space, the width
// rounded up to 8 with 3 px of margin right of the last letter (the outline and the shadow).
inline constexpr int kLeft = 3, kLetterGap = 2, kSpace = 8;

class Builder {
public:
    explicit Builder(const std::vector<SourceWord>& words);
    // Fails (nullopt) if a letter of `text` is not in the font.
    std::optional<Label> Render(const std::string& text) const;
    bool Has(char letter) const;
    // The width of the letter's glyph (the first of its forms), 0 when it is not in the font.
    int GlyphWidth(char letter) const;

private:
    struct Glyph {
        int w = 0;
        std::vector<float> rows;  // w * kHeight
    };
    std::vector<Glyph> glyphs_[256];
    const Glyph* Pick(char letter) const;
};

// Reads one word of the pause font from guest RAM: group 0xB record `message` -> image entry {image header, palette
// header}; C4, 33 px high. False when it is not loaded, or when its picture is no C4 picture 33 px high.
bool ReadWord(uint32_t message, const char* text, SourceWord& out);
// Whether group 0xB holds a picture for `message` (its record's image entry names an image header).
bool WordLoaded(uint32_t message);

}  // namespace font

// ------------------------------------------------------------------------------------------------------------ keys

inline constexpr int32_t kGroup = 0xB;
inline constexpr int32_t kCheatsFirst = 0x100, kCheatsLast = 0x10E;
inline constexpr int32_t kPauseRows = 0x10F;
inline constexpr int32_t kPictureFirst = 0x110, kPictureLast = 0x1FF;
inline constexpr uint32_t kPictureCount = static_cast<uint32_t>(kPictureLast - kPictureFirst + 1);
// *(*TexManSlot(group)) + index * 0x18 = record; the game reads the slots through their copy (mods/tables_layout.h), so
// GameRecord does too. The vanilla address stays for the unit tests, which link no tables layout.
inline constexpr uint32_t kMessageGroups = 0x803E3248;  // tables: vanilla (= mods::tables::kTexManSlots)
inline constexpr uint32_t kRecordSize = 0x18;
inline constexpr uint32_t kBlockEntry = 0x18, kBlockHeader = 0x20, kBlockTexels = 0x60;
inline constexpr const char* kOwner = "runtime:text";

// The record of message `index` of `group` as TexMan::Get would return it for the game's own records (0 when the
// group is not open).
uint32_t GameRecord(int32_t group, int32_t index);

// ---------------------------------------------------------------------------------------------------------- strings

inline constexpr const char* kLangFolder = "lang";
const char* Language();  // "en"

// lang/<code>.toml text: the strings by key (dotted for tables). Problems go to `report` as above.
std::map<std::string, std::string> ParseLang(const std::string& text, const std::string& shown, const std::string& mod,
                                             std::vector<ReportLine>& report);
// Reads <folder>/lang/<Language()>.toml and lang/en.toml of `mod` into the service (no file: no strings). A note per
// file read ("lang/en.toml: 3 strings").
void LoadLanguages(const std::string& mod, const std::filesystem::path& folder, std::vector<ReportLine>& report);
// The string of `key` for `mod`: the current language, then English; nullopt when neither has it.
std::optional<std::string> Get(const std::string& mod, const std::string& key);

// --------------------------------------------------------------------------------------------------------- pictures

struct Picture {
    uint32_t id = 0;       // the picture's message index (kPictureFirst ..), also its handle
    std::string owner;     // a mod id, or "runtime:..."
    std::string text;      // what it shows
    uint32_t record = 0;   // 0 until rendered
    int width = 0;         // 0 until rendered
    bool failed = false;   // the font read from the game lacked a letter (logged once)
};

// A picture of `text` for `owner`; nullopt and `why` when the text is empty, longer than 48 bytes, has a letter the font
// lacks, or every key of the range is taken. The same (owner, text) gives the same picture.
std::optional<uint32_t> Label(const std::string& owner, const std::string& text, std::string* why = nullptr);
// opga.text.label: a key of the mod's lang files gives its string, any other argument is the text itself.
std::optional<uint32_t> LabelFor(const std::string& mod, const std::string& textOrKey, std::string* why = nullptr);
std::optional<Picture> Find(uint32_t picture);
std::vector<Picture> Pictures();  // by id

// The picture's record (see above); renders it first. 0 while the font is not in guest RAM, or when the game's font
// lacks a letter of it.
uint32_t Record(uint32_t picture);
// Reads the source words from guest RAM once group 0xB holds them; true once read.
bool EnsureFont();
size_t FontWords();  // how many source words were read (0 before)

// Called after the service took arena blocks (the boot points it at mods::RecordModRam).
void SetModRamListener(std::function<void()> listener);

// Subscribes the service's providers before the hub freezes (mods::Boot, after the scripts loaded): one menu.texture
// provider per key of kPictureFirst .. kPictureLast (owner kOwner, Tier::Runtime), when any picture exists or a script
// VM runs; and points menu.pause's picture resolver at Record. In text_points.cpp.
void Arm(bool scriptsRunning);

namespace detail {
// Tests only: forget the strings, the pictures, the font, the language (back to "en") and the listener.
void ResetForTesting();
void SetLanguageForTesting(const std::string& code);
// Tests only: the fingerprints a word must have (by message) in place of SourceWords()' (a synthetic font in guest
// memory); ResetForTesting goes back to the game's.
void SetFingerprintsForTesting(std::map<uint32_t, uint64_t> fingerprints);
}  // namespace detail

}  // namespace mods::text
