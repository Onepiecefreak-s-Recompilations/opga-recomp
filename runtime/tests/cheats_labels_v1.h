// The cheats-menu label builder as it was before phase 3 step 9 (runtime/src/hle/opga/cheats_labels.h at fa636e8),
// kept unchanged but for its namespace as the reference opga_text_service_tests holds the text service to: the
// service's labels must be these bytes.
#pragma once

// Pause-menu labels for the Cheats item (cheats_menu.cpp), built from the game's own 33-px menu font.
//
// The game draws its pause-menu text from pre-rendered C4 word images in message group 0xB (vault
// entities/battle-pause-menu-and-cheats). This takes some of those words as they sit in guest RAM, cuts their white
// fill into letters, and lays new labels out of the letters: a C++ port of programs/CheatsMenu/glyphs.mjs, which made
// the labels of the Dolphin patch BP-001. Nothing of the game is shipped: the words are read on the player's machine.
// Pure code (no guest memory access), so it can be checked against glyphs.mjs offline.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CheatsLabelsV1 {

inline constexpr int kHeight = 33;

// One source word: its text (as the image reads), its C4 indices (W * kHeight) and its 16 RGB5A3 palette words.
struct SourceWord {
    std::string text;
    int width = 0;
    std::vector<uint8_t> indices;
    std::vector<uint16_t> palette;
};

// The words glyphs.mjs reads, in its order, by group 0xB message index.
struct SourceSpec {
    uint32_t message;
    const char* text;
};
const std::vector<SourceSpec>& SourceWords();

struct Label {
    int width = 0;               // a multiple of 8
    std::vector<uint8_t> c4;     // GX C4 texels, 8x8 tiles
};

// Palette shared by every label (16 RGB5A3 words): transparent, black in alpha steps, a grey ramp to white.
const std::vector<uint16_t>& Palette();

class Builder {
public:
    explicit Builder(const std::vector<SourceWord>& words);
    // Fails (nullopt) if a letter of `text` is not in the font.
    std::optional<Label> Render(const std::string& text) const;
    bool Has(char letter) const;

private:
    struct Glyph {
        int w = 0;
        std::vector<float> rows;  // w * kHeight
    };
    std::vector<Glyph> glyphs_[256];
    const Glyph* Pick(char letter) const;
};

} // namespace CheatsLabelsV1
