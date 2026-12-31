// The cheats-menu label builder as it was before phase 3 step 9 (runtime/src/hle/opga/cheats_labels.cpp at fa636e8),
// unchanged but for its namespace and include: the reference of opga_text_service_tests.
// cheats_labels.cpp - see cheats_labels.h. Every step mirrors programs/CheatsMenu/glyphs.mjs (same thresholds, same
// order, float32 storage, JavaScript's Math.round), so both produce the same texels from the same words.
#include "cheats_labels_v1.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace CheatsLabelsV1 {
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
    static const std::vector<SourceSpec> words = {
        {0x23, "Command Chart"}, {0x24, "Records"}, {0x25, "Set CPU"}, {0x26, "Fighter Select"}, {0x27, "Main Menu"},
        {0x28, "Forfeit"}, {0x2B, "Easy"}, {0x2C, "Normal"}, {0x2D, "Hard"}, {0x2E, "Hardest"}, {0x2F, "Yes"},
        {0x30, "No"}, {0x32, "Do Nothing"}, {0x33, "Guard"}, {0x34, "Flee"}, {0x35, "Chase"}, {0x36, "Item"},
        {0x37, "Jump"}, {0x38, "Guard Crush"}, {0x39, "Support Attack"}, {0x3A, "Super Attack"},
        {0x40, "Reset Settings"}, {0x55, "Mini Games"}, {0x56, "Vibration"}, {0x57, "On"}, {0x58, "Off"},
        {0x59, "Return"}, {0x5A, "Don't Return"},
    };
    return words;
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
        // touching letters (ff, rf): split the widest part at its thinnest column until the count fits
        while (big.size() < letters.size()) {
            size_t gi = 0;
            for (size_t i = 1; i < big.size(); ++i)
                if (big[i].x1 - big[i].x0 > big[gi].x1 - big[gi].x0) gi = i;
            Component& g = big[gi];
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
            Component right = g;
            right.x0 = cut + 1;
            right.split = true;
            g.x1 = cut;
            big.push_back(right);
            std::stable_sort(big.begin(), big.end(), byX0);
        }
        if (big.size() != letters.size()) continue;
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
    if (const Glyph* m = Pick('m')) {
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
    if (const Glyph *k = Pick('k'), *hg = Pick('H'), *ng = Pick('n'); k && hg && ng) {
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
    if (const Glyph* P = Pick('P')) {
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
                for (int x = 0; x < 3; ++x) C.rows[(s[0] - 1 + y) * 5 + s[1] - 1 + x] = dot[y][x];
        glyphs_[':'] = {std::move(C)};
    }
}

const Builder::Glyph* Builder::Pick(char letter) const {
    const auto& list = glyphs_[static_cast<unsigned char>(letter)];
    return list.empty() ? nullptr : &list.front();
}

bool Builder::Has(char letter) const { return Pick(letter) != nullptr; }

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

} // namespace CheatsLabelsV1
