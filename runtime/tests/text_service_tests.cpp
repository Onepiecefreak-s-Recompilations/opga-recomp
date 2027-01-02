// The text service (runtime/include/mods/text_service.h; docs/mod-system-phase3.md step 9): the label builder against
// the cheats-menu builder it was moved from (tests/cheats_labels_v1.*, the code at fa636e8) on a synthetic font, byte for
// byte; the layout (left margin, letter gap, space, width rounded to 8); the font's letters and the refusal of a text
// with a letter it lacks; lang/<code>.toml strings and the fallback to English; the key ranges and the picture cache;
// the records, image entries, headers, palette and texels the service writes to mod RAM from a font in guest memory,
// and a font read from the game that lacks a letter; P249: the fingerprints, the builder on pictures that are not their
// words (a plain picture crashed it), and words in guest memory that are not the game's left out of the font.
//
// With a file argument (`opga_text_service_tests <dump>`, an OPGA_TEST_TEXT_DUMP file of a game run; tools/mods-check.mjs
// pause-item) it instead renders every label of the dump from the dump's words with the reference builder and compares
// width and texels with what the game wrote, so the game's labels are shown to be the old builder's bytes.
#include "cheats_labels_v1.h"

#include "memory.h"
#include "mods/mod_ram.h"
#include "mods/text_service.h"
#include "system_bridge.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

namespace {

namespace text = mods::text;
namespace font = mods::text::font;
namespace modram = mods::modram;
namespace fs = std::filesystem;

int g_failures = 0;
void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}
bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

// The texts the cheats menu draws (cheats-menu.cpp kCheats), and more.
std::vector<std::string> CheatsTexts() {
    std::vector<std::string> texts{"Cheats"};
    for (const char* name : {"Infinite HP", "Infinite Gauge", "No Knockdown", "Always Defense Break", "Infinite time"}) {
        texts.push_back(std::string(name) + ": Off");
        texts.push_back(std::string(name) + ": On");
    }
    return texts;
}

// --- a synthetic font: each letter a white bar of its own width and height, 3 px apart (the real words are game data
// and are not shipped; the dump mode compares the real ones) ---

constexpr int H = font::kHeight;

bool Tall(char c) { return (c >= 'A' && c <= 'Z') || std::strchr("bdfhklt'", c) != nullptr; }
bool Descends(char c) { return std::strchr("gjpqy", c) != nullptr; }

struct Word {
    std::string text;
    int width = 0;
    std::vector<uint8_t> indices;
};

Word DrawWord(const std::string& text) {
    std::vector<std::pair<int, int>> spans;  // x0, x1 per letter
    int x = 2;
    for (const char c : text) {
        if (c == ' ') {
            x += 6;
            continue;
        }
        const int w = c == '\'' ? 2 : 3 + static_cast<unsigned char>(c) % 5;
        spans.push_back({x, x + w - 1});
        x += w + 3;
    }
    Word word{text, (x + 2 + 7) / 8 * 8, {}};
    word.indices.assign(static_cast<size_t>(word.width) * H, 0);
    size_t k = 0;
    for (const char c : text) {
        if (c == ' ') continue;
        const auto [x0, x1] = spans[k++];
        const int y0 = c == '\'' ? 4 : Tall(c) ? 5 : 12, y1 = c == '\'' ? 7 : Descends(c) ? 30 : 26;
        for (int y = y0; y <= y1; ++y)
            for (int xx = x0; xx <= x1; ++xx) word.indices[static_cast<size_t>(y) * word.width + xx] = 15;
        // a grey edge right of the bar (the soft pixels the builder keeps next to a letter)
        for (int y = y0; y <= y1; ++y) word.indices[static_cast<size_t>(y) * word.width + x1 + 1] = 12;
    }
    return word;
}

// 16 RGB5A3 words: transparent, then a grey ramp to an opaque white at 15.
std::vector<uint16_t> WordPalette() {
    std::vector<uint16_t> palette(16, 0);
    for (int i = 1; i < 16; ++i) {
        const int v = 31 * i / 15;
        palette[i] = static_cast<uint16_t>(0x8000 | v << 10 | v << 5 | v);
    }
    return palette;
}

std::vector<font::SourceWord> SyntheticWords() {
    std::vector<font::SourceWord> words;
    for (const font::SourceSpec& spec : font::SourceWords()) {
        const Word word = DrawWord(spec.text);
        words.push_back({spec.text, word.width, word.indices, WordPalette()});
    }
    return words;
}

std::vector<CheatsLabelsV1::SourceWord> AsReference(const std::vector<font::SourceWord>& words) {
    std::vector<CheatsLabelsV1::SourceWord> out;
    for (const font::SourceWord& w : words) out.push_back({w.text, w.width, w.indices, w.palette});
    return out;
}

// --- the builder against the reference ---

void BuilderMatchesReference() {
    const std::vector<font::SourceWord> words = SyntheticWords();
    const font::Builder builder(words);
    const CheatsLabelsV1::Builder reference(AsReference(words));
    std::vector<std::string> texts = CheatsTexts();
    for (const char* more : {"Mod item", "Command Chart", "Don't Return", "Back", "Kick", "w:w", "Records", "a b  c"}) {
        texts.push_back(more);
    }
    int compared = 0;
    for (const std::string& t : texts) {
        const auto made = builder.Render(t);
        const auto old = reference.Render(t);
        Check(made.has_value() && old.has_value(), "both builders draw \"" + t + "\"");
        if (!made || !old) continue;
        Check(made->width == old->width && made->c4 == old->c4, "\"" + t + "\": the same width and texels as the cheats-menu builder");
        ++compared;
    }
    Check(compared == static_cast<int>(texts.size()), "every text compared");
    Check(font::Palette() == CheatsLabelsV1::Palette(), "the same palette");
    Check(font::SourceWords().size() == CheatsLabelsV1::SourceWords().size(), "the same 28 source words");
    for (size_t i = 0; i < font::SourceWords().size(); ++i) {
        Check(font::SourceWords()[i].message == CheatsLabelsV1::SourceWords()[i].message &&
                  std::string(font::SourceWords()[i].text) == CheatsLabelsV1::SourceWords()[i].text,
              "source word " + std::to_string(i) + " is the same");
    }
    for (const char c : font::Letters()) {
        Check(builder.Has(c) == reference.Has(c) && builder.Has(c), std::string("the font has '") + c + "'");
    }
    Check(!builder.Has('T') && !reference.Has('T') && !builder.Render("Text") && !reference.Render("Text"),
          "neither builder has a capital T");
}

// --- the layout ---

void Layout() {
    const font::Builder builder(SyntheticWords());
    const int wa = builder.GlyphWidth('a'), wb = builder.GlyphWidth('b');
    Check(wa > 0 && wb > 0, "a and b have glyphs");
    auto width = [&](const std::string& t) { return builder.Render(t) ? builder.Render(t)->width : -1; };
    auto expected = [](int end) { return (end - font::kLetterGap + 6 + 7) / 8 * 8; };  // ceil((x - gap + 6) / 8) * 8
    const int one = font::kLeft + wa + font::kLetterGap;
    Check(width("a") == expected(one), "\"a\": 3 px margin, the glyph, rounded up to 8 (" + std::to_string(width("a")) + ")");
    const int two = one + wb + font::kLetterGap;
    Check(width("ab") == expected(two), "\"ab\": the letter gap is 2 px");
    const int spaced = one + font::kSpace + wb + font::kLetterGap;
    Check(width("a b") == expected(spaced), "\"a b\": a space is 8 px");
    for (const std::string& t : CheatsTexts()) {
        const auto label = builder.Render(t);
        Check(label && label->width % 8 == 0 && label->c4.size() == static_cast<size_t>(label->width / 8) * 5 * 32,
              "\"" + t + "\": width a multiple of 8, 5 rows of 8x8 C4 tiles (33 px rounded to 40)");
    }
    // A label's texels: transparent at the left margin, opaque grey-to-white indices (8..15) inside a letter.
    const auto label = builder.Render("Mod item");
    Check(label.has_value(), "\"Mod item\" renders");
    if (label) {
        auto texel = [&](int x, int y) {
            const int tw = label->width / 8;
            const size_t tile = static_cast<size_t>((y / 8) * tw + x / 8) * 32;
            const uint8_t b = label->c4[tile + (y % 8) * 4 + (x % 8) / 2];
            return x % 2 == 0 ? b >> 4 : b & 15;
        };
        Check(texel(0, 0) == 0, "the corner is transparent");
        Check(texel(font::kLeft + 1, 16) >= 8, "inside the M the texel is the fill ramp");
    }
}

// --- the font's letters and refusals ---

void Coverage() {
    Check(font::Letters() == "':ABCDEFGHIJKMNOPRSUVYabcdefghiklmnoprstuwy",
          "the font's letters: " + font::Letters());
    Check(font::MissingLetters("Mod item").empty(), "\"Mod item\" has every letter");
    Check(font::MissingLetters("MOD TEST") == "'T'", "\"MOD TEST\" lacks T: " + font::MissingLetters("MOD TEST"));
    Check(font::MissingLetters("Hitbox Viewer Zz") == "'x', 'Z', 'z'", "x, Z, z named once each in order: " +
                                                                          font::MissingLetters("Hitbox Viewer Zz"));
    Check(font::MissingLetters("caf\xC3\xA9") == "0xC3, 0xA9", "a non-ASCII byte is named by its code");
    text::detail::ResetForTesting();
    std::string why;
    Check(!text::Label("t", "Debug Text", &why) && why == "the game's menu font has no 'T', 'x' (in \"Debug Text\")",
          "a label with letters the font lacks is refused, naming them: " + why);
    Check(!text::Label("t", "   ", &why) && why == "the text is empty", "an empty label is refused");
    Check(!text::Label("t", std::string(49, 'a'), &why) && Has(why, "at most 48"), "a label of 49 bytes is refused");
    Check(text::Label("t", std::string(48, 'a')).has_value(), "48 bytes are taken");
}

// --- strings ---

fs::path TempRoot() {
    static const fs::path root = [] {
        const fs::path path = test::RunTempDir("opga_text_service_tests");
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
        return path;
    }();
    return root;
}

void Strings() {
    text::detail::ResetForTesting();
    std::vector<mods::ReportLine> report;
    const auto strings = text::ParseLang("title = \"Mod item\"\nn = 3\n[pause]\nitem = \"Pause item\"\n[pause.sub]\nx = \"deep\"\n",
                                         "lang/en.toml", "m", report);
    Check(strings.size() == 3 && strings.at("title") == "Mod item" && strings.at("pause.item") == "Pause item" &&
              strings.at("pause.sub.x") == "deep",
          "flat and dotted keys");
    Check(report.size() == 1 && report[0].level == mods::ReportLine::Level::Warning &&
              report[0].text == "lang/en.toml:2: 'n' is not a string (dropped)",
          "a value that is not a string is a warning: " + (report.empty() ? std::string("none") : report[0].text));
    report.clear();
    Check(text::ParseLang("a = \n", "lang/en.toml", "m", report).empty() && !report.empty() &&
              report[0].level == mods::ReportLine::Level::Error && Has(report[0].text, "not valid TOML") &&
              Has(report[0].text, "(no strings)"),
          "a file that is not TOML gives no strings and an error");

    const fs::path mod = TempRoot() / "lang-mod";
    fs::create_directories(mod / "lang");
    std::ofstream(mod / "lang" / "en.toml", std::ios::binary) << "mod_item = \"Mod item\"\nonly_en = \"English\"\n";
    std::ofstream(mod / "lang" / "fr.toml", std::ios::binary) << "mod_item = \"Objet\"\n";
    report.clear();
    text::LoadLanguages("lang-mod", mod, report);
    Check(report.size() == 1 && report[0].text == "lang/en.toml: 2 strings", "one note per file read");
    Check(text::Get("lang-mod", "mod_item") == std::optional<std::string>("Mod item"), "Get in English");
    Check(!text::Get("lang-mod", "missing") && !text::Get("other-mod", "mod_item"), "an unknown key or mod is nullopt");
    Check(std::string(text::Language()) == "en", "the language is English");
    // Another language: its file first, English for what it lacks.
    text::detail::ResetForTesting();
    text::detail::SetLanguageForTesting("fr");
    report.clear();
    text::LoadLanguages("lang-mod", mod, report);
    Check(report.size() == 2, "fr and en read");
    Check(text::Get("lang-mod", "mod_item") == std::optional<std::string>("Objet"), "the current language first");
    Check(text::Get("lang-mod", "only_en") == std::optional<std::string>("English"), "then English");
    Check(!text::Get("lang-mod", "missing"), "then nothing");
    // LabelFor: a key gives its string, anything else is the text.
    text::detail::ResetForTesting();
    report.clear();
    text::LoadLanguages("lang-mod", mod, report);
    const auto byKey = text::LabelFor("lang-mod", "mod_item");
    const auto byText = text::LabelFor("lang-mod", "Mod item");
    Check(byKey && byText && *byKey == *byText && text::Find(*byKey)->text == "Mod item",
          "a lang key and its text give the same picture");
    Check(text::LabelFor("lang-mod", "Records") && text::Find(*text::LabelFor("lang-mod", "Records"))->text == "Records",
          "a text that is no key is the text");
}

// --- keys ---

void Keys() {
    Check(text::kCheatsFirst == 0x100 && text::kCheatsLast < text::kPauseRows && text::kPauseRows < text::kPictureFirst &&
              text::kPictureLast <= 0x7FFF && text::kPictureCount == 240,
          "cheats-menu 0x100-0x10E, the pause rows 0x10F, pictures 0x110-0x1FF");
    Check(text::kCheatsFirst > 0xBD, "every key is past the 0xBD records group 0xB is opened with");
    text::detail::ResetForTesting();
    const auto first = text::Label("a", "Records");
    Check(first == std::optional<uint32_t>(0x110), "the first picture is 0xB:0x110");
    Check(text::Label("a", "Records") == first, "the same owner and text: the same picture");
    Check(text::Label("b", "Records") == std::optional<uint32_t>(0x111), "another owner: a new picture");
    uint32_t last = 0;
    const std::string alpha = "abcdefghiklmnopr";
    for (int i = 0; i < 238; ++i) last = text::Label("c", std::string{'a', alpha[i / 16], alpha[i % 16]}).value_or(0);
    Check(last == 0x1FF, "the 240th picture is 0xB:0x1FF");
    std::string why;
    Check(!text::Label("c", "Kick", &why) && Has(why, "240 pictures"), "the 241st is refused: " + why);
    Check(text::Pictures().size() == 240, "240 pictures listed");
}

// --- records in guest memory ---

constexpr uint32_t kFontBase = 0x80F30000u;  // a fake TPL area in MEM1: records, entries, headers, palettes, texels

void EncodeC4(uint32_t address, const Word& word) {
    const int tw = (word.width + 7) / 8, th = (H + 7) / 8;
    uint32_t p = address;
    for (int ty = 0; ty < th; ++ty)
        for (int tx = 0; tx < tw; ++tx)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; x += 2) {
                    const int X = tx * 8 + x, Y = ty * 8 + y;
                    const int a = Y < H && X < word.width ? word.indices[static_cast<size_t>(Y) * word.width + X] : 0;
                    const int b = Y < H && X + 1 < word.width ? word.indices[static_cast<size_t>(Y) * word.width + X + 1] : 0;
                    Memory::Write8(p++, static_cast<uint8_t>(a << 4 | b));
                }
}

// Group 0xB as TexMan::Open leaves it: the group table word -> a table whose first word is the records (0x18 each).
void InstallFont(const std::vector<std::string>& skip = {}) {
    for (uint32_t a = kFontBase; a < kFontBase + 0x100000; a += 4) Memory::Write32(a, 0);
    const uint32_t table = kFontBase, records = kFontBase + 0x100;
    Memory::Write32(text::kMessageGroups + 4 * text::kGroup, table);
    Memory::Write32(table, records);
    uint32_t heap = kFontBase + 0x2000;
    const std::vector<uint16_t> palette = WordPalette();
    for (const font::SourceSpec& spec : font::SourceWords()) {
        if (std::find(skip.begin(), skip.end(), spec.text) != skip.end()) continue;
        const Word word = DrawWord(spec.text);
        const uint32_t record = records + spec.message * 0x18;
        const uint32_t entry = heap, header = heap + 8, paletteHeader = heap + 0x30, paletteData = heap + 0x40;
        const uint32_t data = (heap + 0x60 + 31) & ~31u;
        Memory::Write32(record, entry);
        Memory::Write32(entry, header);
        Memory::Write32(entry + 4, paletteHeader);
        Memory::Write16(header, H);
        Memory::Write16(header + 2, static_cast<uint16_t>(word.width));
        Memory::Write32(header + 4, 8);
        Memory::Write32(header + 8, data);
        Memory::Write16(paletteHeader, 16);
        Memory::Write32(paletteHeader + 8, paletteData);
        for (uint32_t k = 0; k < 16; ++k) Memory::Write16(paletteData + 2 * k, palette[k]);
        EncodeC4(data, word);
        heap = data + static_cast<uint32_t>((word.width / 8) * 5 * 32) + 0x40;
    }
}

// The synthetic words' fingerprints, which the service takes for the game's in these tests.
std::map<uint32_t, uint64_t> SyntheticFingerprints() {
    std::map<uint32_t, uint64_t> out;
    const std::vector<font::SourceWord> words = SyntheticWords();
    for (size_t i = 0; i < words.size(); ++i) out[font::SourceWords()[i].message] = font::Fingerprint(words[i]);
    return out;
}

void Records() {
    text::detail::ResetForTesting();
    text::detail::SetFingerprintsForTesting(SyntheticFingerprints());
    modram::ResetForTests();
    Memory::Write32(text::kMessageGroups + 4 * text::kGroup, 0);
    const auto picture = text::Label("cheats-menu", "Infinite time: On");
    Check(picture.has_value(), "the cheats label is a picture");
    Check(text::Record(*picture) == 0 && text::FontWords() == 0, "before the font is in RAM: no record, try again later");
    InstallFont();
    Check(text::GameRecord(0xB, 0x23) == kFontBase + 0x100 + 0x23 * 0x18, "GameRecord follows the group table");
    int notified = 0;
    text::SetModRamListener([&] { ++notified; });
    const uint32_t record = text::Record(*picture);
    Check(record != 0 && modram::Contains(record), "the record is in mod RAM");
    Check(text::FontWords() == font::SourceWords().size(), "all 28 words read from guest memory");
    Check(notified == 1, "the listener hears of the new block");
    Check(text::Record(*picture) == record && notified == 1, "a second call returns the same record");
    const CheatsLabelsV1::Builder reference(AsReference(SyntheticWords()));
    const auto old = reference.Render("Infinite time: On");
    Check(old.has_value(), "the reference draws it");
    if (!old || record == 0) return;
    const uint32_t entry = Memory::Read32(record), header = Memory::Read32(entry), palette = Memory::Read32(entry + 4);
    Check(entry == record + text::kBlockEntry && header == record + text::kBlockHeader, "record +0 -> entry -> header in the block");
    Check(Memory::Read32(record + 4) == 0 && Memory::Read32(record + 8) == 0, "record +4 and +8 are 0 (no TPL owner)");
    Check(Memory::Read32(record + 0xC) == 8, "record +0xC: format 8 (C4)");
    Check(Memory::Read16(record + 0x10) == old->width && Memory::Read16(record + 0x12) == 33, "record +0x10 width, +0x12 height 33");
    Check(Memory::Read16(record + 0x14) == 0 && Memory::Read16(record + 0x16) == 0, "record +0x14 tag 0 (the plain TEV)");
    Check(Memory::Read16(header) == 33 && Memory::Read16(header + 2) == old->width && Memory::Read32(header + 4) == 8 &&
              Memory::Read32(header + 8) == record + text::kBlockTexels,
          "the image header: height, width, C4, the texels at +0x60");
    Check(Memory::Read32(header + 0xC) == 0 && Memory::Read32(header + 0x10) == 0 && Memory::Read32(header + 0x14) == 1 &&
              Memory::Read32(header + 0x18) == 1 && Memory::Read32(header + 0x1C) == 0 && Memory::Read32(header + 0x20) == 1,
          "the header's wrap, filters and LOD words as the cheats menu wrote them");
    Check((record + text::kBlockTexels) % 32 == 0, "the texels are 32-byte aligned");
    bool same = true;
    for (size_t i = 0; i < old->c4.size(); ++i) same = same && Memory::Read8(record + text::kBlockTexels + static_cast<uint32_t>(i)) == old->c4[i];
    Check(same, "the texels in guest memory are the reference builder's");
    Check(Memory::Read16(palette) == 16 && Memory::Read8(palette + 2) == 1 && Memory::Read32(palette + 4) == 2 &&
              Memory::Read32(palette + 8) == palette + 0x20,
          "the palette header: 16 entries, RGB5A3, its data");
    bool paletteSame = true;
    for (uint32_t k = 0; k < 16; ++k) paletteSame = paletteSame && Memory::Read16(palette + 0x20 + 2 * k) == font::Palette()[k];
    Check(paletteSame, "the shared palette words");
    const auto second = text::Label("pause-item", "Mod item");
    const uint32_t record2 = text::Record(*second);
    Check(record2 != 0 && Memory::Read32(Memory::Read32(record2) + 4) == palette, "a second picture shares the palette");
    bool owners = false, paletteOwner = false;
    for (const modram::Block& block : modram::Blocks()) {
        owners = owners || (block.address == record && block.owner == "cheats-menu" && block.what == "text: \"Infinite time: On\"");
        paletteOwner = paletteOwner || (block.address == palette && block.owner == text::kOwner);
    }
    Check(owners && paletteOwner, "the blocks are the picture's owner's and the palette runtime:text's");
    Check(text::Find(*picture)->width == old->width && text::Find(*picture)->record == record, "Find shows the record and width");

    // A game font that lacks a letter (the word "Jump" not loaded): the picture is not drawn, once.
    text::detail::ResetForTesting();
    text::detail::SetFingerprintsForTesting(SyntheticFingerprints());
    InstallFont({"Jump"});
    const auto jump = text::Label("m", "Jump");
    Check(jump.has_value(), "Jump passes the letter check (J is a font letter)");
    Check(text::Record(*jump) == 0 && text::Find(*jump)->failed, "the game's font without J: no record, marked failed");
    Check(text::FontWords() == font::SourceWords().size() - 1, "27 words read");
    const auto fine = text::Label("m", "Records");
    Check(text::Record(*fine) != 0, "the other pictures are drawn");
}

// --- P249: pictures that are not the game's words ---

// A word of the synthetic font with its indices replaced by `fill(x, y)`.
font::SourceWord Painted(const std::string& text, const std::function<uint8_t(int, int)>& fill) {
    const Word word = DrawWord(text);
    font::SourceWord out{text, word.width, std::vector<uint8_t>(static_cast<size_t>(word.width) * H, 0), WordPalette()};
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < word.width; ++x) out.indices[static_cast<size_t>(y) * word.width + x] = fill(x, y);
    return out;
}

void NotTheGamesWords() {
    // The fingerprints: 28 different ones for the disc's pictures; one index more changes a word's.
    std::set<uint64_t> seen;
    for (const font::SourceSpec& spec : font::SourceWords()) seen.insert(spec.fingerprint);
    Check(seen.size() == font::SourceWords().size() && !seen.count(0), "28 different fingerprints of the disc's words");
    font::SourceWord word = SyntheticWords()[0];
    const uint64_t before = font::Fingerprint(word);
    word.indices[5 * word.width + 4] ^= 1;
    Check(font::Fingerprint(word) != before, "a changed index changes the fingerprint");

    // The builder on pictures that are not their words (the P249 crash: a plain picture has no part to split): each is
    // left out, the letters come from the other words, and the cheats labels are drawn.
    const std::vector<std::pair<std::string, std::function<uint8_t(int, int)>>> pictures = {
        {"blank", [](int, int) { return uint8_t{0}; }},
        {"one block", [](int, int) { return uint8_t{15}; }},
        {"thin stripes", [](int x, int) { return uint8_t(x % 40 == 0 ? 15 : 0); }},
        {"a marker", [](int x, int y) { return uint8_t(x < 46 && y < 6 ? 15 : 0); }},
        {"dots", [](int x, int y) { return uint8_t((x + y) % 7 == 0 ? 15 : 0); }},
    };
    for (const auto& [name, fill] : pictures) {
        std::vector<font::SourceWord> words = SyntheticWords();
        words[0] = Painted(words[0].text, fill);  // "Command Chart"
        const font::Builder builder(words);
        bool drawn = true;
        for (const std::string& t : CheatsTexts()) drawn = drawn && builder.Render(t).has_value();
        Check(drawn, std::string("\"Command Chart\" as ") + name + ": the cheats labels are drawn from the other words");
        const font::Builder alone({Painted("Command Chart", fill)});
        Check(!alone.Render("Cheats").has_value(), std::string("a font of only ") + name + " draws no label");
    }
    Check(!font::Builder({}).Render("a").has_value() && !font::Builder({}).Has(':'), "a font of no word has no letter");

    // In guest memory: a word whose texels changed and one of another size are left out; the other 26 are the font.
    text::detail::ResetForTesting();
    text::detail::SetFingerprintsForTesting(SyntheticFingerprints());
    modram::ResetForTests();
    InstallFont();
    const uint32_t records = Memory::Read32(Memory::Read32(text::kMessageGroups + 4 * text::kGroup));
    const uint32_t chart = Memory::Read32(Memory::Read32(records + 0x23 * 0x18));  // image header of "Command Chart"
    Memory::Write8(Memory::Read32(chart + 8), Memory::Read8(Memory::Read32(chart + 8)) ^ 0xFF);
    const uint32_t fighter = Memory::Read32(Memory::Read32(records + 0x26 * 0x18));  // "Fighter Select"
    Memory::Write16(fighter, 40);
    const auto cheats = text::Label("cheats-menu", "Cheats");
    Check(cheats && text::Record(*cheats) != 0, "the cheats label is drawn from the game's other words");
    Check(text::FontWords() == font::SourceWords().size() - 2, "26 words read, the changed two left out");
    // With the game's fingerprints none of the synthetic words is the game's: the font is read and has no letter.
    text::detail::ResetForTesting();
    modram::ResetForTests();
    InstallFont();
    const auto none = text::Label("cheats-menu", "Cheats");
    Check(none && text::Record(*none) == 0 && text::Find(*none)->failed, "no word the game's: no record, marked failed");
    Check(text::EnsureFont() && text::FontWords() == 0, "the font is read (no word), so the cheats menu stops asking");
}

// --- the dump of a game run (tools/mods-check.mjs pause-item) ---

std::vector<uint8_t> FromHex(const std::string& hex) {
    std::vector<uint8_t> bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) bytes.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    return bytes;
}

int CompareDump(const char* file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        std::cerr << "FAIL: cannot read " << file << "\n";
        return 1;
    }
    std::vector<font::SourceWord> words;
    struct Dumped {
        std::string owner, text;
        int width = 0;
        std::vector<uint8_t> c4, record;
    };
    std::vector<Dumped> labels;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        std::string kind;
        row >> kind;
        if (kind == "word") {
            std::string message;
            font::SourceWord word;
            row >> message >> word.width;
            row.get();
            std::getline(row, word.text);
            std::string indices, palette;
            std::getline(in, indices);
            std::getline(in, palette);
            for (const char c : indices.substr(8)) word.indices.push_back(static_cast<uint8_t>(std::stoul(std::string(1, c), nullptr, 16)));
            for (size_t i = 8; i + 3 < palette.size(); i += 4) word.palette.push_back(static_cast<uint16_t>(std::stoul(palette.substr(i, 4), nullptr, 16)));
            words.push_back(std::move(word));
        } else if (kind == "label") {
            Dumped label;
            std::string id;
            row >> id >> label.owner >> label.width;
            row.get();
            std::getline(row, label.text);
            std::string c4, record;
            std::getline(in, c4);
            std::getline(in, record);
            label.c4 = FromHex(c4.substr(3));
            label.record = FromHex(record.substr(7));
            labels.push_back(std::move(label));
        }
    }
    const CheatsLabelsV1::Builder reference(AsReference(words));
    int same = 0, cheats = 0;
    for (const Dumped& label : labels) {
        const auto old = reference.Render(label.text);
        const bool match = old && old->width == label.width && old->c4 == label.c4 && label.record.size() == 0x18 &&
                           (label.record[0x10] << 8 | label.record[0x11]) == label.width &&
                           (label.record[0x12] << 8 | label.record[0x13]) == 33 && label.record[0x14] == 0 &&
                           label.record[0x15] == 0;
        std::printf("%s  %-12s %4d px  \"%s\"\n", match ? "same" : "DIFF", label.owner.c_str(), label.width, label.text.c_str());
        same += match ? 1 : 0;
        cheats += label.owner == "cheats-menu" ? 1 : 0;
        Check(match, "the game's label \"" + label.text + "\" (" + label.owner + ") is the reference builder's");
    }
    Check(words.size() == font::SourceWords().size(), "the dump has the 28 source words (" + std::to_string(words.size()) + ")");
    Check(cheats == 11, "the dump has the 11 cheats-menu labels (" + std::to_string(cheats) + ")");
    std::printf("%d of %zu labels of the game run are byte-identical to the cheats-menu builder of fa636e8 (%zu words)\n", same,
                labels.size(), words.size());
    return g_failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) return CompareDump(argv[1]);
    try {
        BuilderMatchesReference();
        Layout();
        Coverage();
        Strings();
        Keys();
        Memory::Init(Memory::Config::GameCubeDefaults());
        Records();
        NotTheGamesWords();
        Memory::Reset();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::printf("text service tests passed\n");
    return 0;
}
