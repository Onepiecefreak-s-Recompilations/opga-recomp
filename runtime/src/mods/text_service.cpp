// The text service (runtime/include/mods/text_service.h; docs/mod-system-phase3.md step 9). The label builder below is
// the bundled cheats-menu's (hle/opga/cheats_labels.cpp until step 9) moved without a change: every step mirrors
// programs/CheatsMenu/glyphs.mjs (same thresholds, same order, float32 storage, JavaScript's Math.round), so both produce
// the same texels from the same words. File-local names carry a Text prefix (the runtime builds in unity groups).
#include "mods/text_service.h"

#include "memory.h"
#include "mods/mod_ram.h"
#include "mods/tables_layout.h"

#include <toml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>
#include <utility>

namespace mods::text {

namespace font {
namespace {

constexpr int H = kHeight;

double JsRound(double v) { return std::floor(v + 0.5); }

std::array<int, 4> Rgb5a3(uint16_t v) {
    if (v & 0x8000) {
        const int r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
        return {r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, 255};
    }
    const int a = (v >> 12) & 7, r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
    return {r * 17, g * 17, b * 17, a << 5 | a << 2 | a >> 1};
}

struct Component {
    std::vector<int> ids;
    int pixels = 0;
    int x0 = 1000000000, x1 = -1, y0 = 1000000000, y1 = -1;
    bool split = false;
};

struct Canvas {
    int w = 0;
    std::vector<float> rows;
    explicit Canvas(int width = 0) : w(width), rows(static_cast<size_t>(width) * H, 0.f) {}
};

struct Box {
    int y0 = H, y1 = -1;
};

template <typename G>
Box BBox(const G& g) {
    Box b;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < g.w; ++x)
            if (g.rows[y * g.w + x] > 0.3) { b.y0 = std::min(b.y0, y); b.y1 = std::max(b.y1, y); }
    return b;
}

template <typename D, typename S>
void Blit(D& dst, const S& src, int dx, int dy, int sx0, int sx1, int sy0 = 0, int sy1 = H) {
    for (int y = sy0; y < sy1; ++y)
        for (int x = sx0; x < sx1; ++x) {
            const int X = x + dx, Y = y + dy;
            if (X < 0 || Y < 0 || X >= dst.w || Y >= H) continue;
            float& d = dst.rows[Y * dst.w + X];
            d = std::max(d, src.rows[y * src.w + x]);
        }
}

bool Contains(const std::vector<int>& ids, int id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

bool Near(const std::vector<int>& lab, int W, int x, int y, const std::vector<int>& ids) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int X = x + dx, Y = y + dy;
            if (X >= 0 && Y >= 0 && X < W && Y < H && Contains(ids, lab[Y * W + X])) return true;
        }
    return false;
}

std::vector<uint8_t> EncodeC4(const std::vector<uint8_t>& idx, int W) {
    const int tw = (W + 7) / 8, th = (H + 7) / 8;
    std::vector<uint8_t> out(static_cast<size_t>(tw) * th * 32);
    size_t p = 0;
    for (int ty = 0; ty < th; ++ty)
        for (int tx = 0; tx < tw; ++tx)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; x += 2) {
                    const int X = tx * 8 + x, Y = ty * 8 + y;
                    const int a = Y < H && X < W ? idx[Y * W + X] : 0;
                    const int b = Y < H && X + 1 < W ? idx[Y * W + X + 1] : 0;
                    out[p++] = static_cast<uint8_t>(a << 4 | b);
                }
    return out;
}

} // namespace

const std::vector<SourceSpec>& SourceWords() {
    // glyphs.mjs SRC: group 0xB index 0x23 + image number of the first TPL, then "Return" / "Don't Return"
    // (0x59 / 0x5A, the confirm selectors' entries in main.dol tables 0x80348478 / 0x80348490 / 0x80348580).
    // The fingerprints (Fingerprint below) are of the pictures as the disc has them: battle/pause/str_pause.pac_eng
    // eng_str_pausemenu.tpl image message - 0x23, eng_str_pausemenu2.tpl image message - 0x59 (P249, computed with
    // tools/gxtex.mjs from data/extract 2027-01-02; the vanilla runs read all 28 from guest RAM with these values).
    static const std::vector<SourceSpec> words = {
        {0x23, "Command Chart", 0x91CF8C8626A410D4ull}, {0x24, "Records", 0x88C6378F988A7ADCull},
        {0x25, "Set CPU", 0x4763255B5EAE2245ull}, {0x26, "Fighter Select", 0x39FD38C20E7EE97Bull},
        {0x27, "Main Menu", 0x7DDCA9AC4ACA64F3ull}, {0x28, "Forfeit", 0x66638425463C9A88ull},
        {0x2B, "Easy", 0x9335D2D0920FD14Full}, {0x2C, "Normal", 0x13E66D4DD0AE5BF9ull},
        {0x2D, "Hard", 0x9EBF49B9391FC696ull}, {0x2E, "Hardest", 0x6428B098497BA722ull},
        {0x2F, "Yes", 0x1D8759002A456295ull}, {0x30, "No", 0x5D219B8FE6B91A73ull},
        {0x32, "Do Nothing", 0x424382264C508DE6ull}, {0x33, "Guard", 0x63DDC291996E30C9ull},
        {0x34, "Flee", 0xCA4793371FA72B77ull}, {0x35, "Chase", 0x16F0111CFEFE3BCFull},
        {0x36, "Item", 0xCAE48557C88CF6E9ull}, {0x37, "Jump", 0xC979195C85C663D4ull},
        {0x38, "Guard Crush", 0x0CD174B6F8C5BF27ull}, {0x39, "Support Attack", 0xF9EFF5F36427A910ull},
        {0x3A, "Super Attack", 0x30B70107461A7163ull}, {0x40, "Reset Settings", 0x043FD6B7F093F721ull},
        {0x55, "Mini Games", 0x2837B304AE959AE9ull}, {0x56, "Vibration", 0x54FC7656CCDD32F1ull},
        {0x57, "On", 0xBB948FB952852C63ull}, {0x58, "Off", 0xC6CA2998E5C1435Dull},
        {0x59, "Return", 0xEC5B63812D8BA693ull}, {0x5A, "Don't Return", 0x4B76D5D89F3B22C4ull},
    };
    return words;
}

uint64_t Fingerprint(const SourceWord& word) {
    uint64_t h = 0xCBF29CE484222325ull;
    const auto eat = [&h](uint8_t byte) {
        h ^= byte;
        h *= 0x100000001B3ull;
    };
    eat(static_cast<uint8_t>(word.width >> 8));
    eat(static_cast<uint8_t>(word.width & 0xFF));
    for (const uint8_t index : word.indices) eat(index);
    for (const uint16_t value : word.palette) {
        eat(static_cast<uint8_t>(value >> 8));
        eat(static_cast<uint8_t>(value & 0xFF));
    }
    return h;
}

const std::vector<uint16_t>& Palette() {
    static const std::vector<uint16_t> palette = [] {
        auto to5a3 = [](int r, int g, int b, int a) -> uint16_t {
            return a >= 255 ? static_cast<uint16_t>(0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3)
                            : static_cast<uint16_t>((a >> 5) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4);
        };
        std::vector<uint16_t> p{to5a3(0, 0, 0, 0)};
        for (int a : {36, 73, 109, 146, 182, 219, 255}) p.push_back(to5a3(0, 0, 0, a));
        for (int v : {40, 70, 100, 130, 160, 190, 220, 247}) p.push_back(to5a3(v, v, v, 255));
        return p;
    }();
    return palette;
}

Builder::Builder(const std::vector<SourceWord>& words) {
    for (const SourceWord& m : words) {
        const int W = m.width;
        if (W <= 0 || m.indices.size() < static_cast<size_t>(W) * H || m.palette.size() < 16) continue;
        std::vector<float> core(static_cast<size_t>(W) * H, 0.f);
        for (int p = 0; p < W * H; ++p) {
            const auto k = Rgb5a3(m.palette[m.indices[p] & 15]);
            core[p] = k[3] >= 250 ? static_cast<float>(std::max(0.0, std::min(1.0, (k[0] - 20) / 227.0))) : 0.f;
        }
        // components (threshold 0.3), in scan order, flood-filled with a stack
        std::vector<int> lab(static_cast<size_t>(W) * H, -1);
        std::vector<Component> comps;
        for (int p = 0; p < W * H; ++p) {
            if (!(core[p] > 0.3 && lab[p] < 0)) continue;
            Component c;
            c.ids = {static_cast<int>(comps.size())};
            std::vector<int> st{p};
            lab[p] = static_cast<int>(comps.size());
            while (!st.empty()) {
                const int q = st.back();
                st.pop_back();
                const int x = q % W, y = q / W;
                ++c.pixels;
                c.x0 = std::min(c.x0, x); c.x1 = std::max(c.x1, x); c.y0 = std::min(c.y0, y); c.y1 = std::max(c.y1, y);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int X = x + dx, Y = y + dy;
                        if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
                        const int r = Y * W + X;
                        if (core[r] > 0.3 && lab[r] < 0) { lab[r] = static_cast<int>(comps.size()); st.push_back(r); }
                    }
            }
            comps.push_back(std::move(c));
        }
        // merge small parts (i/j dots, apostrophe pieces) into the part they sit above / overlap
        std::vector<Component> parts;
        for (const auto& c : comps)
            if (c.pixels >= 3) parts.push_back(c);
        std::stable_sort(parts.begin(), parts.end(), [](const Component& a, const Component& b) { return a.x0 < b.x0; });
        std::vector<Component> big;
        std::vector<Component> small;
        for (const auto& c : parts) {
            if (c.y1 - c.y0 >= 5 || c.pixels > 25) big.push_back(c);
            else small.push_back(c);
        }
        for (const auto& s : small) {
            Component* host = nullptr;
            for (auto& b : big)
                if (s.x0 <= b.x1 + 1 && s.x1 >= b.x0 - 1 && s.y1 < b.y0 + 3) { host = &b; break; }
            if (host) {
                host->ids.insert(host->ids.end(), s.ids.begin(), s.ids.end());
                host->x0 = std::min(host->x0, s.x0); host->x1 = std::max(host->x1, s.x1); host->y0 = std::min(host->y0, s.y0);
            } else {
                big.push_back(s);
            }
        }
        auto byX0 = [](const Component& a, const Component& b) { return a.x0 < b.x0; };
        std::stable_sort(big.begin(), big.end(), byX0);
        std::string letters;
        for (char ch : m.text)
            if (ch != ' ') letters.push_back(ch);
        // touching letters (ff, rf): split the widest part at its thinnest column until the count fits. A picture that
        // is not its word (P249: no part at all, or parts too thin to split) is left out, as a count that does not fit.
        bool splittable = true;
        while (splittable && big.size() < letters.size()) {
            if (big.empty()) { splittable = false; break; }
            size_t gi = 0;
            for (size_t i = 1; i < big.size(); ++i)
                if (big[i].x1 - big[i].x0 > big[gi].x1 - big[gi].x0) gi = i;
            Component& g = big[gi];
            if (g.x1 - g.x0 < 1) { splittable = false; break; }
            auto ink = [&](int x) {
                double s = 0;
                for (int y = 0; y < H; ++y) {
                    const int p = y * W + x;
                    if (Contains(g.ids, lab[p])) s += core[p];
                }
                return s;
            };
            const int w = g.x1 - g.x0;
            const int lo = g.x0 + static_cast<int>(std::floor(w * 0.3)), hi = g.x0 + static_cast<int>(std::ceil(w * 0.7));
            int cut = lo;
            for (int x = lo; x <= hi; ++x)
                if (ink(x) < ink(cut)) cut = x;
            if (cut >= g.x1) { splittable = false; break; }  // the right part would have no column
            Component right = g;
            right.x0 = cut + 1;
            right.split = true;
            g.x1 = cut;
            big.push_back(right);
            std::stable_sort(big.begin(), big.end(), byX0);
        }
        if (!splittable || big.size() != letters.size()) continue;
        for (size_t k = 0; k < big.size(); ++k) {
            const Component& g = big[k];
            Glyph glyph;
            glyph.w = g.x1 - g.x0 + 1;
            glyph.rows.assign(static_cast<size_t>(glyph.w) * H, 0.f);
            for (int y = 0; y < H; ++y)
                for (int x = g.x0; x <= g.x1; ++x) {
                    const int p = y * W + x;
                    if (Contains(g.ids, lab[p]) || (core[p] > 0 && core[p] <= 0.3 && Near(lab, W, x, y, g.ids)))
                        glyph.rows[y * glyph.w + x - g.x0] = core[p];
                }
            // prefer glyphs that were whole components; split ones go last
            bool late = g.split;
            for (const auto& o : big)
                if (o.split && (o.x0 == g.x1 + 1 || o.x1 == g.x0 - 1)) late = true;
            auto& list = glyphs_[static_cast<unsigned char>(letters[k])];
            if (late) list.push_back(std::move(glyph));
            else list.insert(list.begin(), std::move(glyph));
        }
    }

    // --- synthesized letters ---
    // w: the game's 'm' turned upside down, then sheared back to the font's forward slant
    // A letter the synthesis starts from has ink above 0.3 (it came from a part of a word); the checks keep a font read
    // from pictures that are not the game's words (P249) inside its rows.
    const auto inked = [](const Box& b) { return b.y0 <= b.y1; };
    if (const Glyph* m = Pick('m'); m && inked(BBox(*m))) {
        const Box b = BBox(*m);
        Glyph w;
        w.w = m->w + 4;
        w.rows.assign(static_cast<size_t>(w.w) * H, 0.f);
        for (int y = b.y0; y <= b.y1; ++y) {
            const int sy = b.y1 - (y - b.y0);
            const int shift = static_cast<int>(JsRound((y - sy) * -0.18));
            for (int x = 0; x < m->w; ++x) {
                const int X = x + 2 + shift;
                if (X >= 0 && X < w.w) w.rows[y * w.w + X] = std::max(w.rows[y * w.w + X], m->rows[sy * m->w + x]);
            }
        }
        glyphs_['w'] = {std::move(w)};
    }
    // K: the game's 'k' with its arms (right of the stem, x-height part) stretched up to cap height
    if (const Glyph *k = Pick('k'), *hg = Pick('H'), *ng = Pick('n'); k && hg && ng && inked(BBox(*k)) && inked(BBox(*hg)) &&
                                                                     inked(BBox(*ng)) && BBox(*k).y1 > BBox(*hg).y0) {
        const Box kb = BBox(*k), cap = BBox(*hg), xh = BBox(*ng);
        int stemR = 0;
        for (int x = 0; x < k->w; ++x) {
            bool any = false;
            for (int y = kb.y0; y < xh.y0; ++y)
                if (k->rows[y * k->w + x] > 0.3) any = true;
            if (any) stemR = x;
        }
        Canvas K(k->w + 2);
        Blit(K, *k, 0, cap.y0 - kb.y0, 0, stemR + 1);
        const int a0 = xh.y0, a1 = kb.y1, n0 = cap.y0, n1 = kb.y1;
        for (int y = n0; y <= n1; ++y) {
            const double sy = a0 + static_cast<double>(y - n0) * (a1 - a0) / (n1 - n0);
            const int y0 = static_cast<int>(std::floor(sy));
            const double f = sy - y0;
            const int lean = static_cast<int>(JsRound((y - sy) * -0.18));
            for (int x = std::max(0, stemR - 1); x < k->w; ++x) {
                const double v = (1 - f) * k->rows[y0 * k->w + x] + f * k->rows[std::min(y0 + 1, H - 1) * k->w + x];
                const int X = x + lean;
                if (X >= 0 && X < K.w) K.rows[y * K.w + X] = static_cast<float>(std::max<double>(K.rows[y * K.w + X], v));
            }
        }
        glyphs_['K'] = {Glyph{K.w, std::move(K.rows)}};
    }
    // B: the game's 'P' with its bowl repeated below the waist
    if (const Glyph* P = Pick('P'); P && inked(BBox(*P))) {
        const Box b = BBox(*P);
        int stemR = 0;
        for (int x = 0; x < P->w; ++x) {
            int full = 0;
            for (int y = b.y0; y <= b.y1; ++y)
                if (P->rows[y * P->w + x] > 0.5) ++full;
            if (full > (b.y1 - b.y0) * 0.8) stemR = x;
        }
        int waist = b.y0;
        for (int y = b.y0; y <= b.y1; ++y)
            for (int x = stemR + 2; x < P->w; ++x)
                if (P->rows[y * P->w + x] > 0.3) waist = y;
        Canvas B(P->w + 2);
        Blit(B, *P, 0, 0, 0, P->w);
        const int down = b.y1 - waist;
        for (int y = b.y0; y <= waist; ++y) {
            const int Y = y + down;
            const int lean = static_cast<int>(JsRound(-down * 0.18));
            for (int x = stemR + 1; x < P->w; ++x) {
                const int X = x + lean + 1;
                if (X >= 0 && X < B.w && Y < H) B.rows[Y * B.w + X] = std::max(B.rows[Y * B.w + X], P->rows[y * P->w + x]);
            }
        }
        glyphs_['B'] = {Glyph{B.w, std::move(B.rows)}};
    }
    // ':' two round dots, the size of the i-dot, at x-height and on the baseline
    if (const Glyph* ng = Pick('n')) {
        const Box xh = BBox(*ng);
        Glyph C;
        C.w = 5;
        C.rows.assign(static_cast<size_t>(5) * H, 0.f);
        const float dot[3][3] = {{0.5f, 1, 0.5f}, {1, 1, 1}, {0.5f, 1, 0.5f}};
        const int spots[2][2] = {{xh.y0 + 2, 2}, {xh.y1 - 1, 1}};
        for (const auto& s : spots)
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    if (s[0] - 1 + y >= 0 && s[0] - 1 + y < H) C.rows[(s[0] - 1 + y) * 5 + s[1] - 1 + x] = dot[y][x];
        glyphs_[':'] = {std::move(C)};
    }
}

const Builder::Glyph* Builder::Pick(char letter) const {
    const auto& list = glyphs_[static_cast<unsigned char>(letter)];
    return list.empty() ? nullptr : &list.front();
}

bool Builder::Has(char letter) const { return Pick(letter) != nullptr; }

int Builder::GlyphWidth(char letter) const {
    const Glyph* g = Pick(letter);
    return g ? g->w : 0;
}

std::optional<Label> Builder::Render(const std::string& text) const {
    constexpr int kGap = 2, kSpace = 8;
    std::vector<std::pair<const Glyph*, int>> parts;
    int x = 3;
    for (char ch : text) {
        if (ch == ' ') { x += kSpace; continue; }
        const Glyph* g = Pick(ch);
        if (!g) return std::nullopt;
        parts.emplace_back(g, x);
        x += g->w + kGap;
    }
    const int W = static_cast<int>(std::ceil((x - kGap + 6) / 8.0)) * 8;
    Canvas core(W);
    for (const auto& [g, gx] : parts) Blit(core, *g, gx, 0, 0, g->w);

    auto dist = [&](int cx, int cy, int ox, int oy) {
        double d = 9;
        for (int dy = -3; dy <= 3; ++dy)
            for (int dx = -3; dx <= 3; ++dx) {
                const int X = cx - ox + dx, Y = cy - oy + dy;
                if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
                const double v = core.rows[Y * W + X];
                if (v > 0.25) d = std::min(d, std::hypot(static_cast<double>(dx), static_cast<double>(dy)) - (v - 0.5));
            }
        return d;
    };
    std::vector<uint8_t> out(static_cast<size_t>(W) * H, 0);
    for (int y = 0; y < H; ++y)
        for (int xx = 0; xx < W; ++xx) {
            const double v = core.rows[y * W + xx];
            if (v > 0.12) {
                out[y * W + xx] = static_cast<uint8_t>(8 + std::min(7.0, std::max(0.0, JsRound((v * 247 - 40) / 30))));
                continue;
            }
            const double a = std::max(std::min(1.0, std::max(0.0, 2.3 - dist(xx, y, 0, 0))),
                                      0.9 * std::min(1.0, std::max(0.0, 2.0 - dist(xx, y, 1, 2))));
            out[y * W + xx] = a <= 0.08 ? 0 : static_cast<uint8_t>(1 + std::min(6.0, JsRound(a * 7) - 1));
        }
    return Label{W, EncodeC4(out, W)};
}

}  // namespace font

// --------------------------------------------------------------------------------------------- the font's letters

namespace font {

const std::string& Letters() {
    static const std::string letters = [] {
        std::set<char> set{'w', 'K', 'B', ':'};
        for (const SourceSpec& spec : SourceWords()) {
            for (const char* c = spec.text; *c != '\0'; ++c) {
                if (*c != ' ') set.insert(*c);
            }
        }
        return std::string(set.begin(), set.end());
    }();
    return letters;
}

std::string MissingLetters(std::string_view text) {
    std::string named;
    std::set<unsigned char> seen;
    for (const char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (ch == ' ' || Letters().find(ch) != std::string::npos || !seen.insert(c).second) continue;
        char item[16];
        if (c >= 0x21 && c < 0x7F) std::snprintf(item, sizeof item, "'%c'", ch);
        else std::snprintf(item, sizeof item, "0x%02X", c);
        named += (named.empty() ? "" : ", ") + std::string(item);
    }
    return named;
}

bool WordLoaded(uint32_t message) {
    const uint32_t record = GameRecord(kGroup, static_cast<int32_t>(message));
    if (!record || !Memory::Contains(record, 4)) return false;
    const uint32_t entry = Memory::Read32(record);
    return entry != 0 && Memory::Contains(entry, 8) && Memory::Read32(entry) != 0;
}

bool ReadWord(uint32_t message, const char* text, SourceWord& out) {
    if (!WordLoaded(message)) return false;
    const uint32_t entry = Memory::Read32(GameRecord(kGroup, static_cast<int32_t>(message)));
    const uint32_t header = Memory::Read32(entry), palette = Memory::Read32(entry + 4);
    if (!header || !palette || !Memory::Contains(header, 12) || !Memory::Contains(palette, 12)) return false;
    const int h = Memory::Read16(header), w = Memory::Read16(header + 2);
    const uint32_t format = Memory::Read32(header + 4), data = Memory::Read32(header + 8);
    if (h != kHeight || w <= 0 || w > 1024 || format != 8 || !data) return false;
    if (!Memory::Contains(data, static_cast<uint32_t>((w + 7) / 8 * ((h + 7) / 8) * 32))) return false;
    out.text = text;
    out.width = w;
    out.indices.assign(static_cast<size_t>(w) * h, 0);
    const int tw = (w + 7) / 8, th = (h + 7) / 8;
    uint32_t p = data;
    for (int ty = 0; ty < th; ++ty)
        for (int tx = 0; tx < tw; ++tx)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; x += 2) {
                    const uint8_t b = Memory::Read8(p++);
                    const int X = tx * 8 + x, Y = ty * 8 + y;
                    if (Y < h) {
                        if (X < w) out.indices[Y * w + X] = b >> 4;
                        if (X + 1 < w) out.indices[Y * w + X + 1] = b & 15;
                    }
                }
    const uint32_t entries = Memory::Read16(palette), paletteData = Memory::Read32(palette + 8);
    if (entries < 16 || !paletteData || !Memory::Contains(paletteData, 32)) return false;
    out.palette.clear();
    for (uint32_t k = 0; k < 16; ++k) out.palette.push_back(Memory::Read16(paletteData + 2 * k));
    return true;
}

}  // namespace font

uint32_t GameRecord(int32_t group, int32_t index) {
    if (group < 0 || index < 0) return 0;
    const uint32_t groupAddress = tables::TexManSlot(static_cast<uint32_t>(group));
    if (!Memory::Contains(groupAddress, 4)) return 0;
    const uint32_t table = Memory::Read32(groupAddress);
    if (table == 0 || !Memory::Contains(table, 4)) return 0;
    const uint32_t records = Memory::Read32(table);
    return records ? records + static_cast<uint32_t>(index) * kRecordSize : 0;
}

// ----------------------------------------------------------------------------------------------------- the state

namespace {

struct TextState {
    std::mutex mutex;
    std::string language = "en";
    // mod -> language -> key -> string
    std::map<std::string, std::map<std::string, std::map<std::string, std::string>>> strings;
    std::map<uint32_t, Picture> pictures;
    std::map<std::pair<std::string, std::string>, uint32_t> byText;
    std::vector<font::SourceWord> words;
    std::optional<font::Builder> builder;
    std::map<uint32_t, uint64_t> fingerprints;  // tests only (detail::SetFingerprintsForTesting); empty: the game's
    uint32_t palette = 0;  // the shared palette block (header +0, data +0x20)
    std::function<void()> listener;
};

TextState& TextLive() {
    static TextState state;
    return state;
}

constexpr uint32_t kTextMaxBytes = 48;

// --- OPGA_TEST_TEXT_DUMP ---

const char* TextDumpPath() {
    static const char* path = [] {
        const char* value = std::getenv("OPGA_TEST_TEXT_DUMP");
        return value != nullptr && value[0] != '\0' ? value : nullptr;
    }();
    return path;
}

void TextDump(const std::string& lines) {
    const char* path = TextDumpPath();
    if (path == nullptr) return;
    std::ofstream file(path, std::ios::binary | std::ios::app);
    file << lines;
}

std::string TextHexBytes(const uint8_t* bytes, size_t size) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out.push_back(digits[bytes[i] >> 4]);
        out.push_back(digits[bytes[i] & 15]);
    }
    return out;
}

std::string TextGuestHex(uint32_t address, uint32_t size) {
    std::vector<uint8_t> bytes(size);
    for (uint32_t i = 0; i < size; ++i) bytes[i] = Memory::Read8(address + i);
    return TextHexBytes(bytes.data(), bytes.size());
}

void TextDumpWords(const std::vector<font::SourceWord>& words) {
    if (TextDumpPath() == nullptr) return;
    std::string out;
    for (const font::SourceWord& word : words) {
        uint32_t message = 0;
        for (const font::SourceSpec& spec : font::SourceWords()) {
            if (word.text == spec.text) message = spec.message;
        }
        char head[64];
        std::snprintf(head, sizeof head, "word 0x%X %d ", message, word.width);
        out += head + word.text + "\nindices ";
        for (const uint8_t index : word.indices) out.push_back("0123456789abcdef"[index & 15]);
        out += "\npalette ";
        for (const uint16_t value : word.palette) {
            char hex[8];
            std::snprintf(hex, sizeof hex, "%04x", value);
            out += hex;
        }
        out += "\n";
    }
    TextDump(out);
}

// --- the font from guest RAM (the caller holds the lock) ---

// A word is a letter source only when its picture is the game's (P249): a mod may change the pause menu's pictures
// (str_pause.pac_eng, op = "pictures" or "replace"), and letters cut from another picture are not the font's. A loaded
// word that is no C4 picture 33 px high, or whose fingerprint is not the disc's, is left out and named once.
bool TextEnsureFontLocked(TextState& state) {
    if (state.builder) return true;
    std::vector<font::SourceWord> words;
    std::string leftOut;
    size_t loaded = 0;
    for (const font::SourceSpec& spec : font::SourceWords()) {
        if (!font::WordLoaded(spec.message)) continue;
        ++loaded;
        font::SourceWord word;
        const auto expected = state.fingerprints.find(spec.message);
        const uint64_t fingerprint = expected != state.fingerprints.end() ? expected->second : spec.fingerprint;
        if (font::ReadWord(spec.message, spec.text, word) && font::Fingerprint(word) == fingerprint) {
            words.push_back(std::move(word));
            continue;
        }
        char item[64];
        std::snprintf(item, sizeof item, "0x%X \"%s\"", spec.message, spec.text);
        leftOut += (leftOut.empty() ? "" : ", ") + std::string(item);
    }
    if (loaded == 0) return false;  // the menu font is not loaded yet: try again next time
    state.builder.emplace(words);
    if (leftOut.empty()) {
        std::fprintf(stderr, "[mods] text: the game's menu font read from %zu of %zu words of message group 0xB\n",
                     words.size(), font::SourceWords().size());
    } else {
        std::fprintf(stderr,
                     "[mods] text: the game's menu font read from %zu of %zu words of message group 0xB; left out, their "
                     "pictures are not the game's (a mod changed them): %s\n",
                     words.size(), font::SourceWords().size(), leftOut.c_str());
    }
    TextDumpWords(words);
    state.words = std::move(words);
    return true;
}

uint32_t TextEnsurePaletteLocked(TextState& state) {
    if (state.palette != 0) return state.palette;
    const uint32_t block = modram::AllocateQuiet(0x40, kOwner, "text palette (16 RGB5A3 words)");
    if (block == 0) return 0;
    // TPL CLUT header {u16 entries, u8 unpacked, pad, u32 format RGB5A3, u32 data}
    Memory::Write16(block, 16);
    Memory::Write8(block + 2, 1);
    Memory::Write8(block + 3, 0);
    Memory::Write32(block + 4, 2);
    Memory::Write32(block + 8, block + 0x20);
    const std::vector<uint16_t>& palette = font::Palette();
    for (uint32_t k = 0; k < 16; ++k) Memory::Write16(block + 0x20 + 2 * k, palette[k]);
    state.palette = block;
    return block;
}

// Writes the picture's block (see the header) and returns the record.
uint32_t TextWriteLocked(TextState& state, Picture& picture, const font::Label& label) {
    const uint32_t palette = TextEnsurePaletteLocked(state);
    if (palette == 0) return 0;
    const uint32_t size = kBlockTexels + static_cast<uint32_t>(label.c4.size());
    const uint32_t block = modram::AllocateQuiet(size, picture.owner, "text: \"" + picture.text + "\"");
    if (block == 0) return 0;
    const uint32_t record = block, entry = block + kBlockEntry, header = block + kBlockHeader, data = block + kBlockTexels;
    for (uint32_t k = 0; k < 0x24; k += 4) Memory::Write32(header + k, 0);
    // TPL image header like the game's own message textures: C4, clamp, linear, unpacked
    Memory::Write16(header, font::kHeight);
    Memory::Write16(header + 2, static_cast<uint16_t>(label.width));
    Memory::Write32(header + 4, 8);
    Memory::Write32(header + 8, data);
    Memory::Write32(header + 0x14, 1);
    Memory::Write32(header + 0x18, 1);
    Memory::Write32(header + 0x20, 1);
    Memory::Write32(entry, header);
    Memory::Write32(entry + 4, palette);
    // message record {image entry, TPL base (0: not the owner), 0, u32 format 8, u16 W, u16 H, u16 tag 0, pad}
    for (uint32_t k = 0; k < kRecordSize; k += 4) Memory::Write32(record + k, 0);
    Memory::Write32(record, entry);
    Memory::Write32(record + 0xC, 8);
    Memory::Write16(record + 0x10, static_cast<uint16_t>(label.width));
    Memory::Write16(record + 0x12, font::kHeight);
    for (size_t i = 0; i < label.c4.size(); ++i) Memory::Write8(data + static_cast<uint32_t>(i), label.c4[i]);
    if (TextDumpPath() != nullptr) {
        char head[96];
        std::snprintf(head, sizeof head, "label 0x%X %s %d ", picture.id, picture.owner.c_str(), label.width);
        TextDump(head + picture.text + "\nc4 " + TextGuestHex(data, static_cast<uint32_t>(label.c4.size())) +
                 "\nrecord " + TextGuestHex(record, kRecordSize) + "\n");
    }
    return record;
}

void TextMergeTable(const toml::ordered_value& table, const std::string& prefix, const std::string& shown,
                    const std::string& mod, std::map<std::string, std::string>& out, std::vector<ReportLine>& report) {
    for (const auto& [key, value] : table.as_table()) {
        const std::string name = prefix.empty() ? key : prefix + "." + key;
        if (value.is_table()) {
            TextMergeTable(value, name, shown, mod, out, report);
        } else if (value.is_string()) {
            out[name] = value.as_string();
        } else {
            const toml::source_location where = value.location();
            const std::string at = where.is_ok() ? shown + ":" + std::to_string(where.first_line_number()) : shown;
            report.push_back({ReportLine::Level::Warning, mod, at + ": '" + name + "' is not a string (dropped)"});
        }
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------- strings

const char* Language() { return TextLive().language.c_str(); }

std::map<std::string, std::string> ParseLang(const std::string& text, const std::string& shown, const std::string& mod,
                                             std::vector<ReportLine>& report) {
    std::map<std::string, std::string> strings;
    std::istringstream stream{text};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) {
        for (const toml::error_info& error : parsed.unwrap_err()) {
            int line = 0;
            if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                line = static_cast<int>(error.locations().front().first.first_line_number());
            }
            std::string message = error.title();
            if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
            report.push_back({ReportLine::Level::Error, mod,
                              (line > 0 ? shown + ":" + std::to_string(line) : shown) + ": not valid TOML: " + message +
                                  " (no strings)"});
        }
        return strings;
    }
    TextMergeTable(parsed.unwrap(), "", shown, mod, strings, report);
    return strings;
}

void LoadLanguages(const std::string& mod, const std::filesystem::path& folder, std::vector<ReportLine>& report) {
    TextState& state = TextLive();
    std::vector<std::string> codes{state.language};
    if (state.language != "en") codes.push_back("en");
    for (const std::string& code : codes) {
        const std::filesystem::path file = folder / kLangFolder / (code + ".toml");
        std::error_code ec;
        if (!std::filesystem::is_regular_file(file, ec)) continue;
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        const std::string shown = std::string(kLangFolder) + "/" + code + ".toml";
        std::map<std::string, std::string> strings = ParseLang(text.str(), shown, mod, report);
        report.push_back({ReportLine::Level::Note, mod, shown + ": " + std::to_string(strings.size()) + " strings"});
        std::lock_guard<std::mutex> lock(state.mutex);
        state.strings[mod][code] = std::move(strings);
    }
}

std::optional<std::string> Get(const std::string& mod, const std::string& key) {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto found = state.strings.find(mod);
    if (found == state.strings.end()) return std::nullopt;
    for (const std::string& code : {state.language, std::string("en")}) {
        const auto language = found->second.find(code);
        if (language == found->second.end()) continue;
        const auto value = language->second.find(key);
        if (value != language->second.end()) return value->second;
    }
    return std::nullopt;
}

// --------------------------------------------------------------------------------------------------------- pictures

std::optional<uint32_t> Label(const std::string& owner, const std::string& text, std::string* why) {
    auto fail = [&](const std::string& reason) -> std::optional<uint32_t> {
        if (why) *why = reason;
        return std::nullopt;
    };
    if (text.empty() || text.find_first_not_of(' ') == std::string::npos) return fail("the text is empty");
    if (text.size() > kTextMaxBytes) {
        return fail("\"" + text + "\" is " + std::to_string(text.size()) + " bytes long; a label holds at most " +
                    std::to_string(kTextMaxBytes));
    }
    const std::string missing = font::MissingLetters(text);
    if (!missing.empty()) return fail("the game's menu font has no " + missing + " (in \"" + text + "\")");
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto known = state.byText.find({owner, text});
    if (known != state.byText.end()) return known->second;
    if (state.pictures.size() >= kPictureCount) {
        return fail("the text service holds " + std::to_string(kPictureCount) + " pictures and all are taken");
    }
    const uint32_t id = kPictureFirst + static_cast<uint32_t>(state.pictures.size());
    Picture picture;
    picture.id = id;
    picture.owner = owner;
    picture.text = text;
    state.pictures[id] = picture;
    state.byText[{owner, text}] = id;
    return id;
}

std::optional<uint32_t> LabelFor(const std::string& mod, const std::string& textOrKey, std::string* why) {
    const std::optional<std::string> string = Get(mod, textOrKey);
    return Label(mod, string ? *string : textOrKey, why);
}

std::optional<Picture> Find(uint32_t picture) {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto found = state.pictures.find(picture);
    if (found == state.pictures.end()) return std::nullopt;
    return found->second;
}

std::vector<Picture> Pictures() {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    std::vector<Picture> all;
    for (const auto& [id, picture] : state.pictures) all.push_back(picture);
    return all;
}

uint32_t Record(uint32_t id) {
    TextState& state = TextLive();
    std::function<void()> listener;
    uint32_t record = 0;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        const auto found = state.pictures.find(id);
        if (found == state.pictures.end()) return 0;
        Picture& picture = found->second;
        if (picture.record != 0 || picture.failed) return picture.record;
        if (!TextEnsureFontLocked(state)) return 0;
        const std::optional<font::Label> label = state.builder->Render(picture.text);
        if (!label) {
            std::string missing;
            for (const char ch : picture.text) {
                if (ch == ' ' || state.builder->Has(ch) || missing.find(ch) != std::string::npos) continue;
                missing += ch;
            }
            std::string named;
            for (const char ch : missing) named += (named.empty() ? "'" : ", '") + std::string(1, ch) + "'";
            std::fprintf(stderr,
                         "[mods] text: the game's menu font (%zu words read) has no %s for \"%s\" (%s); the picture is "
                         "not drawn\n",
                         state.words.size(), named.c_str(), picture.text.c_str(), picture.owner.c_str());
            picture.failed = true;
            return 0;
        }
        record = TextWriteLocked(state, picture, *label);
        if (record == 0) {
            picture.failed = true;
            return 0;
        }
        picture.record = record;
        picture.width = label->width;
        listener = state.listener;
    }
    if (listener) listener();
    return record;
}

bool EnsureFont() {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    return TextEnsureFontLocked(state);
}

size_t FontWords() {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.words.size();
}

void SetModRamListener(std::function<void()> listener) {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.listener = std::move(listener);
}

void detail::ResetForTesting() {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.language = "en";
    state.strings.clear();
    state.pictures.clear();
    state.byText.clear();
    state.words.clear();
    state.builder.reset();
    state.fingerprints.clear();
    state.palette = 0;
    state.listener = nullptr;
}

void detail::SetFingerprintsForTesting(std::map<uint32_t, uint64_t> fingerprints) {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.fingerprints = std::move(fingerprints);
}

void detail::SetLanguageForTesting(const std::string& code) {
    TextState& state = TextLive();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.language = code;
}

}  // namespace mods::text
