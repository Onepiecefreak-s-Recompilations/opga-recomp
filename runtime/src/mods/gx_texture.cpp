// GX textures, GX TPL files and PNG pictures for mod packs (runtime/include/mods/gx_texture.h; P244). A port of
// tools/gxtex.mjs: the same layouts, the same encoders.
#include "mods/gx_texture.h"

#include "mods/fsm_writer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace mods::gx {

namespace {

void SetError(std::string* error, const std::string& text) {
    if (error) *error = text;
}

struct Block {
    uint32_t w, h, bits;
};
std::optional<Block> BlockOf(uint32_t format) {
    switch (format) {
    case kI4: case kC4: case kCMPR: return Block{8, 8, 4};
    case kI8: case kIA4: case kC8: return Block{8, 4, 8};
    case kIA8: case kRGB565: case kRGB5A3: case kC14X2: return Block{4, 4, 16};
    case kRGBA8: return Block{4, 4, 32};
    default: return std::nullopt;
    }
}

uint32_t PaletteSize(uint32_t format) { return format == kC4 ? 16u : format == kC8 ? 256u : 16384u; }

// ---- channels (aurora's ExpandTo8) ----
constexpr uint8_t E3(uint32_t n) { return static_cast<uint8_t>((n << 5) | (n << 2) | (n >> 1)); }
constexpr uint8_t E4(uint32_t n) { return static_cast<uint8_t>(n * 17); }
constexpr uint8_t E5(uint32_t n) { return static_cast<uint8_t>((n << 3) | (n >> 2)); }
constexpr uint8_t E6(uint32_t n) { return static_cast<uint8_t>((n << 2) | (n >> 4)); }

struct Back {
    std::array<uint8_t, 256> q3{}, q4{}, q5{}, q6{};
    Back() {
        Fill(q3, 3, E3);
        Fill(q4, 4, E4);
        Fill(q5, 5, E5);
        Fill(q6, 6, E6);
    }
    static void Fill(std::array<uint8_t, 256>& t, uint32_t bits, uint8_t (*expand)(uint32_t)) {
        const uint32_t max = (1u << bits) - 1;
        for (uint32_t v = 0; v < 256; ++v) {
            uint32_t best = 0, bd = 1000;
            for (uint32_t n = 0; n <= max; ++n) {
                const uint32_t d = static_cast<uint32_t>(std::abs(static_cast<int>(expand(n)) - static_cast<int>(v)));
                if (d < bd) {
                    bd = d;
                    best = n;
                }
            }
            t[v] = static_cast<uint8_t>(best);
        }
    }
};
const Back& Q() {
    static const Back back;
    return back;
}

uint8_t Luminance(uint32_t r, uint32_t g, uint32_t b) { return static_cast<uint8_t>((77 * r + 150 * g + 29 * b + 128) >> 8); }

int Diff(int a, int b) { return a > b ? a - b : b - a; }

uint16_t ToRgb5a3(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const Back& q = Q();
    const uint32_t a3 = q.q3[a];
    const uint16_t translucent = static_cast<uint16_t>((a3 << 12) | (q.q4[r] << 8) | (q.q4[g] << 4) | q.q4[b]);
    if (a3 != 7) return translucent;
    const uint16_t opaque = static_cast<uint16_t>(0x8000 | (q.q5[r] << 10) | (q.q5[g] << 5) | q.q5[b]);
    const int d5 = Diff(E5(q.q5[r]), r) + Diff(E5(q.q5[g]), g) + Diff(E5(q.q5[b]), b) + (255 - a);
    const int d4 = Diff(E4(q.q4[r]), r) + Diff(E4(q.q4[g]), g) + Diff(E4(q.q4[b]), b) + Diff(E3(7), a);
    return d4 < d5 ? translucent : opaque;
}
void FromRgb5a3(uint32_t v, uint8_t* o) {
    if (v & 0x8000) {
        o[0] = E5((v >> 10) & 31); o[1] = E5((v >> 5) & 31); o[2] = E5(v & 31); o[3] = 255;
    } else {
        o[0] = E4((v >> 8) & 15); o[1] = E4((v >> 4) & 15); o[2] = E4(v & 15); o[3] = E3((v >> 12) & 7);
    }
}
uint16_t ToRgb565(uint8_t r, uint8_t g, uint8_t b) {
    const Back& q = Q();
    return static_cast<uint16_t>((q.q5[r] << 11) | (q.q6[g] << 5) | q.q5[b]);
}
void FromRgb565(uint32_t v, uint8_t* o) {
    o[0] = E5((v >> 11) & 31); o[1] = E6((v >> 5) & 63); o[2] = E5(v & 31); o[3] = 255;
}
uint16_t ToIa8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) { return static_cast<uint16_t>((a << 8) | Luminance(r, g, b)); }
void FromIa8(uint32_t v, uint8_t* o) {
    o[0] = o[1] = o[2] = static_cast<uint8_t>(v & 0xFF);
    o[3] = static_cast<uint8_t>(v >> 8);
}
uint16_t PaletteEncode(uint32_t format, const uint8_t* p) {
    switch (format) {
    case kPaletteIA8: return ToIa8(p[0], p[1], p[2], p[3]);
    case kPaletteRGB565: return ToRgb565(p[0], p[1], p[2]);
    default: return ToRgb5a3(p[0], p[1], p[2], p[3]);
    }
}
void PaletteDecode(uint32_t format, uint32_t v, uint8_t* o) {
    switch (format) {
    case kPaletteIA8: FromIa8(v, o); break;
    case kPaletteRGB565: FromRgb565(v, o); break;
    default: FromRgb5a3(v, o); break;
    }
}

uint32_t Be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]; }
uint16_t Be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
void Put32(std::vector<uint8_t>& o, size_t at, uint32_t v) {
    o[at] = static_cast<uint8_t>(v >> 24); o[at + 1] = static_cast<uint8_t>(v >> 16);
    o[at + 2] = static_cast<uint8_t>(v >> 8); o[at + 3] = static_cast<uint8_t>(v);
}
void Put16(std::vector<uint8_t>& o, size_t at, uint32_t v) {
    o[at] = static_cast<uint8_t>(v >> 8); o[at + 1] = static_cast<uint8_t>(v);
}

// Calls fn(i, x, y) for each texel i of the stream, padding texels too.
template <typename F>
void ForTexels(uint32_t width, uint32_t height, uint32_t bw, uint32_t bh, F&& fn) {
    uint32_t i = 0;
    for (uint32_t by = 0; by < height; by += bh) {
        for (uint32_t bx = 0; bx < width; bx += bw) {
            for (uint32_t y = 0; y < bh; ++y) {
                for (uint32_t x = 0; x < bw; ++x) fn(i++, bx + x, by + y);
            }
        }
    }
}

uint32_t LevelBytes(uint32_t format, uint32_t w, uint32_t h, uint32_t levels) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < levels; ++i) {
        n += TextureBytes(format, w, h);
        w = std::max(1u, w >> 1);
        h = std::max(1u, h >> 1);
    }
    return n;
}

// ---- CMPR ----
uint8_t Blend35(uint32_t a, uint32_t b) { return static_cast<uint8_t>((3 * a + 5 * b) >> 3); }
void CmprPalette(uint16_t c0, uint16_t c1, uint8_t* out) {
    FromRgb565(c0, out);
    FromRgb565(c1, out + 4);
    if (c0 > c1) {
        for (int k = 0; k < 3; ++k) {
            out[8 + k] = Blend35(out[4 + k], out[k]);
            out[12 + k] = Blend35(out[k], out[4 + k]);
        }
        out[11] = 255; out[15] = 255;
    } else {
        for (int k = 0; k < 3; ++k) {
            out[8 + k] = static_cast<uint8_t>((out[k] + out[4 + k]) >> 1);
            out[12 + k] = out[8 + k];
        }
        out[11] = 255; out[15] = 0;
    }
}

uint8_t Clamp8(double x) { return static_cast<uint8_t>(std::clamp(std::lround(x), 0l, 255l)); }

void EncodeCmprBlock(const uint8_t* block, uint8_t* out) {
    std::array<int, 16> opaque{};
    int count = 0;
    bool transparent = false;
    for (int t = 0; t < 16; ++t) {
        if (block[t * 4 + 3] < 128) transparent = true;
        else opaque[count++] = t;
    }
    if (count == 0) {
        std::memset(out, 0, 4);
        std::memset(out + 4, 0xFF, 4);
        return;
    }
    std::array<std::array<double, 3>, 16> pts{};
    for (int j = 0; j < count; ++j) {
        for (int k = 0; k < 3; ++k) pts[j][k] = block[opaque[j] * 4 + k];
    }
    struct Result {
        double err = std::numeric_limits<double>::infinity();
        std::array<uint8_t, 16> idx{};
        uint16_t c0 = 0, c1 = 0;
        bool valid = false;
    };
    const auto evaluate = [&](uint16_t c0, uint16_t c1) {
        uint8_t pal[16];
        CmprPalette(c0, c1, pal);
        const bool four = c0 > c1;
        Result r;
        r.idx.fill(3);
        r.c0 = c0;
        r.c1 = c1;
        r.err = 0;
        r.valid = true;
        for (int j = 0; j < count; ++j) {
            int best = 0;
            double bd = std::numeric_limits<double>::infinity();
            for (int k = 0; k < (four ? 4 : 3); ++k) {
                const double d0 = pal[k * 4] - pts[j][0], d1 = pal[k * 4 + 1] - pts[j][1], d2 = pal[k * 4 + 2] - pts[j][2];
                const double d = d0 * d0 + d1 * d1 + d2 * d2;
                if (d < bd) {
                    bd = d;
                    best = k;
                }
            }
            r.idx[opaque[j]] = static_cast<uint8_t>(best);
            r.err += bd;
        }
        return r;
    };
    Result best;
    const auto tryPair = [&](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        const uint16_t ka = ToRgb565(Clamp8(a[0]), Clamp8(a[1]), Clamp8(a[2]));
        const uint16_t kb = ToRgb565(Clamp8(b[0]), Clamp8(b[1]), Clamp8(b[2]));
        const uint16_t hi = std::max(ka, kb), lo = std::min(ka, kb);
        if (!transparent && hi != lo) {
            const Result r = evaluate(hi, lo);
            if (!best.valid || r.err < best.err) best = r;
        }
        const Result r = evaluate(lo, hi);
        if (!best.valid || r.err < best.err) best = r;
    };
    // Least squares endpoints for the indexes of `r`.
    const auto refine = [&](const Result& r, std::array<double, 3>& e0, std::array<double, 3>& e1) {
        const bool four = r.c0 > r.c1;
        const double w4[4] = {1, 0, 5.0 / 8, 3.0 / 8}, w3[4] = {1, 0, 0.5, -1};
        const double* wOf = four ? w4 : w3;
        double aa = 0, ab = 0, bb = 0;
        std::array<double, 3> ax{}, bx{};
        for (int j = 0; j < count; ++j) {
            const double w = wOf[r.idx[opaque[j]]];
            if (w < 0) continue;
            const double u = 1 - w;
            aa += w * w; ab += w * u; bb += u * u;
            for (int k = 0; k < 3; ++k) {
                ax[k] += w * pts[j][k];
                bx[k] += u * pts[j][k];
            }
        }
        const double det = aa * bb - ab * ab;
        if (std::fabs(det) < 1e-9) return false;
        for (int k = 0; k < 3; ++k) {
            e0[k] = (ax[k] * bb - bx[k] * ab) / det;
            e1[k] = (bx[k] * aa - ax[k] * ab) / det;
        }
        return true;
    };
    std::array<double, 3> mean{};
    for (int j = 0; j < count; ++j) {
        for (int k = 0; k < 3; ++k) mean[k] += pts[j][k] / count;
    }
    double cov[6] = {0, 0, 0, 0, 0, 0};
    for (int j = 0; j < count; ++j) {
        const double d0 = pts[j][0] - mean[0], d1 = pts[j][1] - mean[1], d2 = pts[j][2] - mean[2];
        cov[0] += d0 * d0; cov[1] += d0 * d1; cov[2] += d0 * d2; cov[3] += d1 * d1; cov[4] += d1 * d2; cov[5] += d2 * d2;
    }
    std::array<double, 3> v{1, 1, 1};
    for (int it = 0; it < 8; ++it) {
        const std::array<double, 3> nv{cov[0] * v[0] + cov[1] * v[1] + cov[2] * v[2], cov[1] * v[0] + cov[3] * v[1] + cov[4] * v[2],
                                       cov[2] * v[0] + cov[4] * v[1] + cov[5] * v[2]};
        const double len = std::sqrt(nv[0] * nv[0] + nv[1] * nv[1] + nv[2] * nv[2]);
        if (len < 1e-9) break;
        for (int k = 0; k < 3; ++k) v[k] = nv[k] / len;
    }
    double tmin = std::numeric_limits<double>::infinity(), tmax = -tmin;
    std::array<double, 3> pmin = pts[0], pmax = pts[0], lo{255, 255, 255}, hi{0, 0, 0};
    for (int j = 0; j < count; ++j) {
        const double t = (pts[j][0] - mean[0]) * v[0] + (pts[j][1] - mean[1]) * v[1] + (pts[j][2] - mean[2]) * v[2];
        if (t < tmin) { tmin = t; pmin = pts[j]; }
        if (t > tmax) { tmax = t; pmax = pts[j]; }
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], pts[j][k]);
            hi[k] = std::max(hi[k], pts[j][k]);
        }
    }
    tryPair(pmin, pmax);
    tryPair({mean[0] + tmin * v[0], mean[1] + tmin * v[1], mean[2] + tmin * v[2]},
            {mean[0] + tmax * v[0], mean[1] + tmax * v[1], mean[2] + tmax * v[2]});
    tryPair(lo, hi);
    tryPair({lo[0], lo[1], hi[2]}, {hi[0], hi[1], lo[2]});
    tryPair({lo[0], hi[1], lo[2]}, {hi[0], lo[1], hi[2]});
    tryPair({hi[0], lo[1], lo[2]}, {lo[0], hi[1], hi[2]});
    for (int it = 0; it < 3 && best.err > 0; ++it) {
        std::array<double, 3> e0{}, e1{};
        if (!refine(best, e0, e1)) break;
        const double before = best.err;
        tryPair(e0, e1);
        if (best.err >= before) break;
    }
    out[0] = static_cast<uint8_t>(best.c0 >> 8); out[1] = static_cast<uint8_t>(best.c0);
    out[2] = static_cast<uint8_t>(best.c1 >> 8); out[3] = static_cast<uint8_t>(best.c1);
    for (int y = 0; y < 4; ++y) {
        out[4 + y] = static_cast<uint8_t>((best.idx[y * 4] << 6) | (best.idx[y * 4 + 1] << 4) | (best.idx[y * 4 + 2] << 2) |
                                          best.idx[y * 4 + 3]);
    }
}

// ---- palette quantisation ----
using Vec4 = std::array<double, 4>;
double Dist(const Vec4& a, const Vec4& b) {
    const double d0 = a[0] - b[0], d1 = a[1] - b[1], d2 = a[2] - b[2], d3 = a[3] - b[3];
    return d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3;
}
Vec4 Premultiplied(const uint8_t* c) {
    const double a = c[3] / 255.0;
    return {c[0] * a, c[1] * a, c[2] * a, static_cast<double>(c[3])};
}
struct Colour {
    uint32_t key = 0;
    Vec4 v{};
    uint64_t n = 0;
};

std::vector<Vec4> MedianCut(std::vector<Colour> colours, uint32_t count) {
    std::vector<Vec4> out;
    if (colours.empty() || count == 0) return out;
    struct Box {
        std::vector<Colour> c;
        int axis = 0;
        double score = -1;
    };
    const auto stat = [](Box& box) {
        double best = -1;
        int axis = 0;
        for (int k = 0; k < 4; ++k) {
            double lo = std::numeric_limits<double>::infinity(), hi = -lo;
            for (const Colour& c : box.c) {
                lo = std::min(lo, c.v[k]);
                hi = std::max(hi, c.v[k]);
            }
            if (hi - lo > best) {
                best = hi - lo;
                axis = k;
            }
        }
        uint64_t weight = 0;
        for (const Colour& c : box.c) weight += c.n;
        box.axis = axis;
        box.score = box.c.size() > 1 ? best * std::sqrt(static_cast<double>(weight)) : -1;
    };
    std::vector<Box> boxes(1);
    boxes[0].c = std::move(colours);
    stat(boxes[0]);
    while (boxes.size() < count) {
        int pick = -1;
        double score = 0;
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].score > score) {
                score = boxes[i].score;
                pick = static_cast<int>(i);
            }
        }
        if (pick < 0) break;
        Box& box = boxes[static_cast<size_t>(pick)];
        const int axis = box.axis;
        std::stable_sort(box.c.begin(), box.c.end(), [axis](const Colour& a, const Colour& b) { return a.v[axis] < b.v[axis]; });
        uint64_t total = 0;
        for (const Colour& c : box.c) total += c.n;
        uint64_t run = 0;
        size_t cut = 1;
        for (size_t i = 0; i + 1 < box.c.size(); ++i) {
            run += box.c[i].n;
            cut = i + 1;
            if (run * 2 >= total) break;
        }
        Box second;
        second.c.assign(box.c.begin() + static_cast<std::ptrdiff_t>(cut), box.c.end());
        box.c.resize(cut);
        stat(box);
        stat(second);
        boxes.push_back(std::move(second));
    }
    for (const Box& box : boxes) {
        Vec4 s{0, 0, 0, 0};
        double t = 0;
        for (const Colour& c : box.c) {
            for (int k = 0; k < 4; ++k) s[k] += c.v[k] * static_cast<double>(c.n);
            t += static_cast<double>(c.n);
        }
        for (double& x : s) x /= t;
        out.push_back(s);
    }
    return out;
}

void KMeans(const std::vector<Colour>& colours, std::vector<Vec4>& centres, int iterations) {
    if (centres.empty()) return;
    for (int it = 0; it < iterations; ++it) {
        std::vector<std::array<double, 5>> sums(centres.size(), std::array<double, 5>{0, 0, 0, 0, 0});
        for (const Colour& c : colours) {
            size_t best = 0;
            double bd = std::numeric_limits<double>::infinity();
            for (size_t j = 0; j < centres.size(); ++j) {
                const double d = Dist(centres[j], c.v);
                if (d < bd) {
                    bd = d;
                    best = j;
                }
            }
            auto& s = sums[best];
            const double n = static_cast<double>(c.n);
            for (int k = 0; k < 4; ++k) s[k] += c.v[k] * n;
            s[4] += n;
        }
        bool moved = false;
        for (size_t j = 0; j < centres.size(); ++j) {
            const auto& s = sums[j];
            if (s[4] == 0) continue;
            const Vec4 q{s[0] / s[4], s[1] / s[4], s[2] / s[4], s[3] / s[4]};
            if (std::fabs(q[0] - centres[j][0]) + std::fabs(q[1] - centres[j][1]) + std::fabs(q[2] - centres[j][2]) +
                    std::fabs(q[3] - centres[j][3]) > 0.01) {
                moved = true;
            }
            centres[j] = q;
        }
        if (!moved) break;
    }
}

struct Quantized {
    std::vector<uint16_t> palette;
    std::vector<uint16_t> indices;
};

Quantized Quantize(const Picture& picture, uint32_t count, uint32_t paletteFormat) {
    const size_t n = size_t{picture.width} * picture.height;
    std::vector<uint32_t> keys(n);
    std::unordered_map<uint32_t, uint64_t> hist;
    std::vector<uint32_t> order;  // keys in order of first use
    for (size_t i = 0; i < n; ++i) {
        const uint32_t k = PaletteEncode(paletteFormat, &picture.rgba[i * 4]);
        keys[i] = k;
        auto [it, fresh] = hist.emplace(k, 0);
        if (fresh) order.push_back(k);
        ++it->second;
    }
    Quantized q;
    q.indices.resize(n);
    if (hist.size() <= count) {
        std::unordered_map<uint32_t, uint16_t> index;
        for (const uint32_t k : order) {
            index.emplace(k, static_cast<uint16_t>(q.palette.size()));
            q.palette.push_back(static_cast<uint16_t>(k));
        }
        for (size_t i = 0; i < n; ++i) q.indices[i] = index[keys[i]];
        return q;
    }
    std::vector<Colour> colours;
    int64_t transparentKey = -1;
    uint8_t tmp[4];
    for (const uint32_t k : order) {
        PaletteDecode(paletteFormat, k, tmp);
        if (tmp[3] == 0) {
            if (transparentKey < 0 || k == 0) transparentKey = k;
            continue;
        }
        colours.push_back({k, Premultiplied(tmp), hist[k]});
    }
    const uint32_t slots = count - (transparentKey >= 0 ? 1u : 0u);
    std::vector<Vec4> centres = MedianCut(colours, slots);
    KMeans(colours, centres, 8);
    if (transparentKey >= 0) q.palette.push_back(static_cast<uint16_t>(transparentKey));
    std::unordered_map<uint32_t, bool> seen;
    for (const uint16_t k : q.palette) seen[k] = true;
    for (const Vec4& c : centres) {
        const long a = std::clamp(std::lround(c[3]), 0l, 255l);
        if (a == 0) continue;
        uint8_t rgba[4];
        for (int k = 0; k < 3; ++k) rgba[k] = Clamp8(c[k] * 255.0 / static_cast<double>(a));
        rgba[3] = static_cast<uint8_t>(a);
        const uint16_t key = PaletteEncode(paletteFormat, rgba);
        if (!seen[key]) {
            seen[key] = true;
            q.palette.push_back(key);
        }
    }
    std::vector<Vec4> pv;
    for (const uint16_t k : q.palette) {
        PaletteDecode(paletteFormat, k, tmp);
        pv.push_back(Premultiplied(tmp));
    }
    std::unordered_map<uint32_t, uint16_t> nearest;
    for (const uint32_t k : order) {
        PaletteDecode(paletteFormat, k, tmp);
        if (tmp[3] == 0 && transparentKey >= 0) {
            nearest[k] = 0;
            continue;
        }
        const Vec4 v = Premultiplied(tmp);
        size_t best = 0;
        double bd = std::numeric_limits<double>::infinity();
        for (size_t j = 0; j < pv.size(); ++j) {
            const double d = Dist(pv[j], v);
            if (d < bd) {
                bd = d;
                best = j;
            }
        }
        nearest[k] = static_cast<uint16_t>(best);
    }
    for (size_t i = 0; i < n; ++i) q.indices[i] = nearest[keys[i]];
    return q;
}

uint32_t Align32(uint32_t x) { return (x + 31u) & ~31u; }

// ---- PNG ----
bool Unfilter(std::vector<uint8_t>& raw, uint32_t height, uint32_t stride, uint32_t bpp, std::vector<uint8_t>& px,
              std::string* error) {
    px.assign(size_t{height} * stride, 0);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t f = raw[size_t{y} * (stride + 1)];
        const uint8_t* src = &raw[size_t{y} * (stride + 1) + 1];
        uint8_t* dst = &px[size_t{y} * stride];
        const uint8_t* up = y ? dst - stride : nullptr;
        for (uint32_t x = 0; x < stride; ++x) {
            const int a = x >= bpp ? dst[x - bpp] : 0, b = up ? up[x] : 0, c = up && x >= bpp ? up[x - bpp] : 0;
            int v = src[x];
            switch (f) {
            case 0: break;
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) >> 1; break;
            case 4: {
                const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                break;
            }
            default: SetError(error, "PNG: filter type " + std::to_string(f)); return false;
            }
            dst[x] = static_cast<uint8_t>(v);
        }
    }
    return true;
}

}  // namespace

std::optional<uint32_t> FormatByName(std::string_view name) {
    std::string s(name);
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    static const std::pair<const char*, uint32_t> names[] = {{"I4", kI4}, {"I8", kI8}, {"IA4", kIA4}, {"IA8", kIA8},
        {"RGB565", kRGB565}, {"RGB5A3", kRGB5A3}, {"RGBA8", kRGBA8}, {"C4", kC4}, {"C8", kC8}, {"C14X2", kC14X2}, {"CMPR", kCMPR}};
    for (const auto& [n, f] : names) {
        if (s == n) return f;
    }
    return std::nullopt;
}

std::optional<uint32_t> PaletteFormatByName(std::string_view name) {
    std::string s(name);
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (s == "IA8") return kPaletteIA8;
    if (s == "RGB565") return kPaletteRGB565;
    if (s == "RGB5A3") return kPaletteRGB5A3;
    return std::nullopt;
}

const char* FormatName(uint32_t format) {
    switch (format) {
    case kI4: return "I4";
    case kI8: return "I8";
    case kIA4: return "IA4";
    case kIA8: return "IA8";
    case kRGB565: return "RGB565";
    case kRGB5A3: return "RGB5A3";
    case kRGBA8: return "RGBA8";
    case kC4: return "C4";
    case kC8: return "C8";
    case kC14X2: return "C14X2";
    case kCMPR: return "CMPR";
    default: return "?";
    }
}

const char* PaletteFormatName(uint32_t format) {
    return format == kPaletteIA8 ? "IA8" : format == kPaletteRGB565 ? "RGB565" : format == kPaletteRGB5A3 ? "RGB5A3" : "?";
}

bool IsPaletted(uint32_t format) { return format == kC4 || format == kC8 || format == kC14X2; }

uint32_t TextureBytes(uint32_t format, uint32_t width, uint32_t height) {
    const auto b = BlockOf(format);
    if (!b) return 0;
    return (width + b->w - 1) / b->w * b->w * ((height + b->h - 1) / b->h * b->h) * b->bits / 8;
}

std::optional<Tpl> ParseTpl(const uint8_t* data, size_t size, std::string* error) {
    if (size < 12 || Be32(data) != kTplMagic) {
        SetError(error, "not a GX TPL (magic 0x0020AF30)");
        return std::nullopt;
    }
    const uint32_t count = Be32(data + 4), table = Be32(data + 8);
    if (count > 0x10000 || uint64_t{table} + uint64_t{count} * 8 > size) {
        SetError(error, "the TPL's table of " + std::to_string(count) + " images runs past its " + std::to_string(size) + " bytes");
        return std::nullopt;
    }
    Tpl tpl;
    for (uint32_t i = 0; i < count; ++i) {
        const std::string which = "image " + std::to_string(i) + ": ";
        const uint32_t ih = Be32(data + table + i * 8), ph = Be32(data + table + i * 8 + 4);
        if (ih == 0 || uint64_t{ih} + 0x24 > size) {
            SetError(error, which + "the header is outside the file");
            return std::nullopt;
        }
        Image im;
        im.height = Be16(data + ih);
        im.width = Be16(data + ih + 2);
        im.format = Be32(data + ih + 4);
        im.wrapS = Be32(data + ih + 0xC);
        im.wrapT = Be32(data + ih + 0x10);
        im.minFilter = Be32(data + ih + 0x14);
        im.magFilter = Be32(data + ih + 0x18);
        const uint32_t bias = Be32(data + ih + 0x1C);
        std::memcpy(&im.lodBias, &bias, 4);
        im.edgeLod = data[ih + 0x20];
        im.minLod = data[ih + 0x21];
        im.maxLod = data[ih + 0x22];
        im.unpacked = data[ih + 0x23];
        if (!BlockOf(im.format)) {
            SetError(error, which + "GX format " + std::to_string(im.format) + " is not known");
            return std::nullopt;
        }
        const uint32_t at = Be32(data + ih + 8);
        const uint32_t bytes = LevelBytes(im.format, im.width, im.height, uint32_t{im.maxLod} + 1);
        if (uint64_t{at} + bytes > size) {
            SetError(error, which + std::to_string(bytes) + " bytes of texels run past the file");
            return std::nullopt;
        }
        im.data.assign(data + at, data + at + bytes);
        if (ph != 0) {
            if (uint64_t{ph} + 0xC > size) {
                SetError(error, which + "the palette header is outside the file");
                return std::nullopt;
            }
            Palette p;
            p.count = Be16(data + ph);
            p.unpacked = data[ph + 2];
            p.pad = data[ph + 3];
            p.format = Be32(data + ph + 4);
            const uint32_t pd = Be32(data + ph + 8);
            if (uint64_t{pd} + uint64_t{p.count} * 2 > size) {
                SetError(error, which + "the palette runs past the file");
                return std::nullopt;
            }
            p.data.assign(data + pd, data + pd + size_t{p.count} * 2);
            im.palette = std::move(p);
        } else if (IsPaletted(im.format)) {
            SetError(error, which + FormatName(im.format) + " without a palette");
            return std::nullopt;
        }
        tpl.images.push_back(std::move(im));
    }
    return tpl;
}

std::vector<uint8_t> WriteTpl(const Tpl& tpl) {
    const uint32_t n = static_cast<uint32_t>(tpl.images.size());
    const uint32_t table = 0xC;
    uint32_t at = table + n * 8;
    std::vector<uint32_t> palHeader(n, 0), palData(n, 0), imgHeader(n, 0), imgData(n, 0);
    bool anyPalette = false;
    for (uint32_t i = 0; i < n; ++i) {
        if (tpl.images[i].palette) {
            palHeader[i] = at;
            at += 0xC;
            anyPalette = true;
        }
    }
    if (anyPalette) at = Align32(at);
    for (uint32_t i = 0; i < n; ++i) {
        if (tpl.images[i].palette) {
            palData[i] = at;
            at += static_cast<uint32_t>(tpl.images[i].palette->data.size());
        }
    }
    for (uint32_t i = 0; i < n; ++i) {
        imgHeader[i] = at;
        at += 0x24;
    }
    at = Align32(at);
    for (uint32_t i = 0; i < n; ++i) {
        imgData[i] = at;
        at = Align32(at + static_cast<uint32_t>(tpl.images[i].data.size()));
    }
    std::vector<uint8_t> out(at, 0);
    Put32(out, 0, kTplMagic);
    Put32(out, 4, n);
    Put32(out, 8, table);
    for (uint32_t i = 0; i < n; ++i) {
        const Image& im = tpl.images[i];
        Put32(out, table + i * 8, imgHeader[i]);
        Put32(out, table + i * 8 + 4, im.palette ? palHeader[i] : 0);
        const uint32_t h = imgHeader[i];
        Put16(out, h, im.height);
        Put16(out, h + 2, im.width);
        Put32(out, h + 4, im.format);
        Put32(out, h + 8, imgData[i]);
        Put32(out, h + 0xC, im.wrapS);
        Put32(out, h + 0x10, im.wrapT);
        Put32(out, h + 0x14, im.minFilter);
        Put32(out, h + 0x18, im.magFilter);
        uint32_t bias = 0;
        std::memcpy(&bias, &im.lodBias, 4);
        Put32(out, h + 0x1C, bias);
        out[h + 0x20] = im.edgeLod;
        out[h + 0x21] = im.minLod;
        out[h + 0x22] = im.maxLod;
        out[h + 0x23] = im.unpacked;
        std::copy(im.data.begin(), im.data.end(), out.begin() + imgData[i]);
        if (im.palette) {
            const uint32_t p = palHeader[i];
            Put16(out, p, im.palette->count);
            out[p + 2] = im.palette->unpacked;
            out[p + 3] = im.palette->pad;
            Put32(out, p + 4, im.palette->format);
            Put32(out, p + 8, palData[i]);
            std::copy(im.palette->data.begin(), im.palette->data.end(), out.begin() + palData[i]);
        }
    }
    return out;
}

std::optional<Picture> Decode(const Image& image, std::string* error) {
    const uint32_t w = image.width, h = image.height, format = image.format;
    if (!BlockOf(format)) {
        SetError(error, "GX format " + std::to_string(format) + " is not known");
        return std::nullopt;
    }
    if (image.data.size() < TextureBytes(format, w, h)) {
        SetError(error, "the texels are short");
        return std::nullopt;
    }
    Picture pic;
    pic.width = w;
    pic.height = h;
    pic.rgba.assign(size_t{w} * h * 4, 0);
    const uint8_t* d = image.data.data();
    const auto put = [&](uint32_t x, uint32_t y, const uint8_t* c) {
        if (x >= w || y >= h) return;
        std::memcpy(&pic.rgba[(size_t{y} * w + x) * 4], c, 4);
    };
    std::vector<uint8_t> palette;
    if (IsPaletted(format)) {
        if (!image.palette) {
            SetError(error, std::string(FormatName(format)) + " needs a palette");
            return std::nullopt;
        }
        palette.resize(size_t{image.palette->count} * 4);
        for (uint32_t k = 0; k < image.palette->count; ++k) {
            PaletteDecode(image.palette->format, Be16(&image.palette->data[k * 2]), &palette[k * 4]);
        }
    }
    const auto pal = [&](uint32_t k, uint32_t x, uint32_t y) {
        static const uint8_t none[4] = {0, 0, 0, 0};
        put(x, y, k * 4 < palette.size() ? &palette[k * 4] : none);
    };
    uint8_t c[4];
    switch (format) {
    case kI4:
        ForTexels(w, h, 8, 8, [&](uint32_t i, uint32_t x, uint32_t y) {
            c[0] = c[1] = c[2] = c[3] = E4((d[i >> 1] >> ((i & 1) ? 0 : 4)) & 15);
            put(x, y, c);
        });
        break;
    case kI8:
        ForTexels(w, h, 8, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            c[0] = c[1] = c[2] = c[3] = d[i];
            put(x, y, c);
        });
        break;
    case kIA4:
        ForTexels(w, h, 8, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            c[0] = c[1] = c[2] = E4(d[i] & 15);
            c[3] = E4(d[i] >> 4);
            put(x, y, c);
        });
        break;
    case kIA8:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            c[0] = c[1] = c[2] = d[i * 2 + 1];
            c[3] = d[i * 2];
            put(x, y, c);
        });
        break;
    case kRGB565:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            FromRgb565(Be16(d + i * 2), c);
            put(x, y, c);
        });
        break;
    case kRGB5A3:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            FromRgb5a3(Be16(d + i * 2), c);
            put(x, y, c);
        });
        break;
    case kRGBA8: {
        uint32_t block = 0;
        for (uint32_t by = 0; by < h; by += 4) {
            for (uint32_t bx = 0; bx < w; bx += 4, ++block) {
                const uint8_t* o = d + size_t{block} * 64;
                for (uint32_t t = 0; t < 16; ++t) {
                    c[0] = o[t * 2 + 1]; c[1] = o[32 + t * 2]; c[2] = o[32 + t * 2 + 1]; c[3] = o[t * 2];
                    put(bx + (t & 3), by + (t >> 2), c);
                }
            }
        }
        break;
    }
    case kC4:
        ForTexels(w, h, 8, 8, [&](uint32_t i, uint32_t x, uint32_t y) { pal((d[i >> 1] >> ((i & 1) ? 0 : 4)) & 15, x, y); });
        break;
    case kC8:
        ForTexels(w, h, 8, 4, [&](uint32_t i, uint32_t x, uint32_t y) { pal(d[i], x, y); });
        break;
    case kC14X2:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) { pal(Be16(d + i * 2) & 0x3FFF, x, y); });
        break;
    case kCMPR: {
        size_t o = 0;
        uint8_t table[16];
        for (uint32_t by = 0; by < h; by += 8) {
            for (uint32_t bx = 0; bx < w; bx += 8) {
                for (uint32_t sub = 0; sub < 4; ++sub, o += 8) {
                    const uint32_t sx = bx + (sub & 1) * 4, sy = by + (sub >> 1) * 4;
                    CmprPalette(Be16(d + o), Be16(d + o + 2), table);
                    for (uint32_t y = 0; y < 4; ++y) {
                        const uint8_t bits = d[o + 4 + y];
                        for (uint32_t x = 0; x < 4; ++x) put(sx + x, sy + y, &table[((bits >> (6 - 2 * x)) & 3) * 4]);
                    }
                }
            }
        }
        break;
    }
    default: break;
    }
    return pic;
}

std::optional<Image> Encode(const Picture& picture, uint32_t format, uint32_t paletteFormat, std::string* error) {
    const uint32_t w = picture.width, h = picture.height;
    if (!BlockOf(format)) {
        SetError(error, "GX format " + std::to_string(format) + " is not known");
        return std::nullopt;
    }
    if (w == 0 || h == 0 || w > 1024 || h > 1024) {
        SetError(error, "a GX texture is 1 to 1024 texels a side (this picture is " + std::to_string(w) + " x " +
                            std::to_string(h) + ")");
        return std::nullopt;
    }
    if (picture.rgba.size() != size_t{w} * h * 4) {
        SetError(error, "the picture's pixels do not match its size");
        return std::nullopt;
    }
    if (paletteFormat > kPaletteRGB5A3) {
        SetError(error, "palette format " + std::to_string(paletteFormat) + " is not known");
        return std::nullopt;
    }
    Image im;
    im.width = static_cast<uint16_t>(w);
    im.height = static_cast<uint16_t>(h);
    im.format = format;
    im.data.assign(TextureBytes(format, w, h), 0);
    uint8_t* d = im.data.data();
    const uint8_t* rgba = picture.rgba.data();
    static const uint8_t zero[4] = {0, 0, 0, 0};
    const auto at = [&](uint32_t x, uint32_t y) -> const uint8_t* {
        return x < w && y < h ? rgba + (size_t{y} * w + x) * 4 : zero;
    };
    const Back& q = Q();
    const auto lum = [&](const uint8_t* p) { return Luminance(p[0], p[1], p[2]); };
    switch (format) {
    case kI4:
        ForTexels(w, h, 8, 8, [&](uint32_t i, uint32_t x, uint32_t y) {
            d[i >> 1] = static_cast<uint8_t>(d[i >> 1] | (q.q4[lum(at(x, y))] << ((i & 1) ? 0 : 4)));
        });
        break;
    case kI8:
        ForTexels(w, h, 8, 4, [&](uint32_t i, uint32_t x, uint32_t y) { d[i] = lum(at(x, y)); });
        break;
    case kIA4:
        ForTexels(w, h, 8, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            const uint8_t* p = at(x, y);
            d[i] = static_cast<uint8_t>((q.q4[p[3]] << 4) | q.q4[lum(p)]);
        });
        break;
    case kIA8:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            const uint8_t* p = at(x, y);
            d[i * 2] = p[3];
            d[i * 2 + 1] = lum(p);
        });
        break;
    case kRGB565:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            const uint8_t* p = at(x, y);
            Put16(im.data, size_t{i} * 2, ToRgb565(p[0], p[1], p[2]));
        });
        break;
    case kRGB5A3:
        ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) {
            const uint8_t* p = at(x, y);
            Put16(im.data, size_t{i} * 2, ToRgb5a3(p[0], p[1], p[2], p[3]));
        });
        break;
    case kRGBA8: {
        uint32_t block = 0;
        for (uint32_t by = 0; by < h; by += 4) {
            for (uint32_t bx = 0; bx < w; bx += 4, ++block) {
                uint8_t* b = d + size_t{block} * 64;
                for (uint32_t t = 0; t < 16; ++t) {
                    const uint8_t* p = at(bx + (t & 3), by + (t >> 2));
                    b[t * 2] = p[3]; b[t * 2 + 1] = p[0]; b[32 + t * 2] = p[1]; b[32 + t * 2 + 1] = p[2];
                }
            }
        }
        break;
    }
    case kC4:
    case kC8:
    case kC14X2: {
        const uint32_t size = PaletteSize(format);
        const Quantized qz = Quantize(picture, size, paletteFormat);
        if (qz.palette.size() > size) {
            SetError(error, "the picture has more colours than the palette holds");
            return std::nullopt;
        }
        const auto index = [&](uint32_t x, uint32_t y) -> uint32_t { return x < w && y < h ? qz.indices[size_t{y} * w + x] : 0; };
        if (format == kC4) {
            ForTexels(w, h, 8, 8, [&](uint32_t i, uint32_t x, uint32_t y) {
                d[i >> 1] = static_cast<uint8_t>(d[i >> 1] | (index(x, y) << ((i & 1) ? 0 : 4)));
            });
        } else if (format == kC8) {
            ForTexels(w, h, 8, 4, [&](uint32_t i, uint32_t x, uint32_t y) { d[i] = static_cast<uint8_t>(index(x, y)); });
        } else {
            ForTexels(w, h, 4, 4, [&](uint32_t i, uint32_t x, uint32_t y) { Put16(im.data, size_t{i} * 2, index(x, y)); });
        }
        Palette p;
        p.format = paletteFormat;
        p.count = static_cast<uint16_t>(format == kC14X2 ? std::max<size_t>(16, (qz.palette.size() + 15) & ~size_t{15}) : size);
        p.data.assign(size_t{p.count} * 2, 0);
        for (size_t k = 0; k < qz.palette.size(); ++k) Put16(p.data, k * 2, qz.palette[k]);
        im.palette = std::move(p);
        break;
    }
    case kCMPR: {
        size_t o = 0;
        uint8_t block[64];
        for (uint32_t by = 0; by < h; by += 8) {
            for (uint32_t bx = 0; bx < w; bx += 8) {
                for (uint32_t sub = 0; sub < 4; ++sub, o += 8) {
                    const uint32_t sx = bx + (sub & 1) * 4, sy = by + (sub >> 1) * 4;
                    for (uint32_t t = 0; t < 16; ++t) {
                        // Padding texels repeat the edge, so they do not force the transparent mode.
                        const uint8_t* p = at(std::min(w - 1, sx + (t & 3)), std::min(h - 1, sy + (t >> 2)));
                        std::memcpy(block + t * 4, p, 4);
                    }
                    EncodeCmprBlock(block, d + o);
                }
            }
        }
        break;
    }
    default: break;
    }
    return im;
}

Picture Fit(const Picture& picture, uint32_t width, uint32_t height) {
    const uint32_t sw = picture.width, sh = picture.height;
    if ((sw == width && sh == height) || sw == 0 || sh == 0 || width == 0 || height == 0) return picture;
    Picture out;
    out.width = width;
    out.height = height;
    out.rgba.assign(size_t{width} * height * 4, 0);
    for (uint32_t y = 0; y < height; ++y) {
        const double y0 = static_cast<double>(y) * sh / height, y1 = static_cast<double>(y + 1) * sh / height;
        for (uint32_t x = 0; x < width; ++x) {
            const double x0 = static_cast<double>(x) * sw / width, x1 = static_cast<double>(x + 1) * sw / width;
            double r = 0, g = 0, b = 0, a = 0, t = 0;
            for (uint32_t sy = static_cast<uint32_t>(y0); sy < std::min<double>(sh, std::ceil(y1)); ++sy) {
                const double wy = std::min(y1, sy + 1.0) - std::max(y0, static_cast<double>(sy));
                for (uint32_t sx = static_cast<uint32_t>(x0); sx < std::min<double>(sw, std::ceil(x1)); ++sx) {
                    const double wgt = wy * (std::min(x1, sx + 1.0) - std::max(x0, static_cast<double>(sx)));
                    const uint8_t* p = &picture.rgba[(size_t{sy} * sw + sx) * 4];
                    r += p[0] * p[3] * wgt; g += p[1] * p[3] * wgt; b += p[2] * p[3] * wgt; a += p[3] * wgt; t += wgt;
                }
            }
            uint8_t* o = &out.rgba[(size_t{y} * width + x) * 4];
            if (a > 0) {
                o[0] = Clamp8(r / a); o[1] = Clamp8(g / a); o[2] = Clamp8(b / a);
            }
            o[3] = t > 0 ? Clamp8(a / t) : 0;
        }
    }
    return out;
}

std::optional<Picture> ReadPng(const uint8_t* data, size_t size, std::string* error) {
    static const uint8_t signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (size < 8 || std::memcmp(data, signature, 8) != 0) {
        SetError(error, "not a PNG");
        return std::nullopt;
    }
    size_t p = 8;
    const uint8_t* ihdr = nullptr;
    const uint8_t* plte = nullptr;
    size_t plteSize = 0;
    const uint8_t* trns = nullptr;
    size_t trnsSize = 0;
    std::vector<uint8_t> idat;
    while (p + 12 <= size) {
        const uint32_t len = Be32(data + p);
        const std::string type(reinterpret_cast<const char*>(data + p + 4), 4);
        if (uint64_t{p} + 12 + len > size) {
            SetError(error, "PNG: chunk " + type + " runs past the file");
            return std::nullopt;
        }
        const uint8_t* body = data + p + 8;
        if (type == "IHDR" && len >= 13) ihdr = body;
        else if (type == "PLTE") { plte = body; plteSize = len; }
        else if (type == "tRNS") { trns = body; trnsSize = len; }
        else if (type == "IDAT") idat.insert(idat.end(), body, body + len);
        else if (type == "IEND") break;
        p += 12 + size_t{len};
    }
    if (!ihdr) {
        SetError(error, "PNG: no IHDR");
        return std::nullopt;
    }
    const uint32_t width = Be32(ihdr), height = Be32(ihdr + 4), depth = ihdr[8], type = ihdr[9];
    if (ihdr[10] != 0 || ihdr[11] != 0) {
        SetError(error, "PNG: unknown compression or filter method");
        return std::nullopt;
    }
    if (ihdr[12] != 0) {
        SetError(error, "PNG: interlaced (Adam7) pictures are not read; save it without interlacing");
        return std::nullopt;
    }
    const uint32_t channels = type == 0 ? 1 : type == 2 ? 3 : type == 3 ? 1 : type == 4 ? 2 : type == 6 ? 4 : 0;
    const bool depthOk = (depth == 8 || depth == 16) ? type != 3 || depth == 8
                                                     : (depth == 1 || depth == 2 || depth == 4) && (type == 0 || type == 3);
    if (channels == 0 || !depthOk) {
        SetError(error, "PNG: colour type " + std::to_string(type) + " with bit depth " + std::to_string(depth));
        return std::nullopt;
    }
    if (width == 0 || height == 0 || width > 16384 || height > 16384) {
        SetError(error, "PNG: size " + std::to_string(width) + " x " + std::to_string(height));
        return std::nullopt;
    }
    const uint32_t bpp = std::max(1u, (channels * depth) >> 3);
    const uint32_t stride = (width * channels * depth + 7) / 8;
    std::vector<uint8_t> raw;
    std::string why;
    if (!fsm::DecodeMethod7(idat.data(), idat.size(), size_t{height} * (stride + 1), raw, &why)) {
        SetError(error, "PNG: the image data: " + why);
        return std::nullopt;
    }
    std::vector<uint8_t> px;
    if (!Unfilter(raw, height, stride, bpp, px, error)) return std::nullopt;
    const auto sample = [&](uint32_t y, uint32_t i) -> uint32_t {  // 8-bit value (palette indexes as they are)
        const uint8_t* row = &px[size_t{y} * stride];
        if (depth == 8) return row[i];
        if (depth == 16) return row[i * 2];
        const uint32_t bit = i * depth;
        const uint32_t v = (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1);
        return type == 3 ? v : (v * 255 + ((1u << depth) - 1) / 2) / ((1u << depth) - 1);
    };
    const auto rawSample = [&](uint32_t y, uint32_t i) -> uint32_t {  // the sample as stored
        const uint8_t* row = &px[size_t{y} * stride];
        if (depth == 16) return Be16(row + i * 2);
        if (depth == 8) return row[i];
        const uint32_t bit = i * depth;
        return (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1);
    };
    Picture pic;
    pic.width = width;
    pic.height = height;
    pic.rgba.assign(size_t{width} * height * 4, 0);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            uint8_t* o = &pic.rgba[(size_t{y} * width + x) * 4];
            if (type == 3) {
                const uint32_t k = sample(y, x);
                if (!plte || k * 3 + 2 >= plteSize) {
                    SetError(error, "PNG: a palette index past the palette");
                    return std::nullopt;
                }
                o[0] = plte[k * 3]; o[1] = plte[k * 3 + 1]; o[2] = plte[k * 3 + 2];
                o[3] = trns && k < trnsSize ? trns[k] : 255;
            } else if (type == 0 || type == 4) {
                o[0] = o[1] = o[2] = static_cast<uint8_t>(sample(y, x * channels));
                o[3] = type == 4 ? static_cast<uint8_t>(sample(y, x * 2 + 1)) : 255;
                if (type == 0 && trns && trnsSize >= 2 && rawSample(y, x) == Be16(trns)) o[3] = 0;
            } else {
                for (uint32_t k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(sample(y, x * channels + k));
                o[3] = type == 6 ? static_cast<uint8_t>(sample(y, x * 4 + 3)) : 255;
                if (type == 2 && trns && trnsSize >= 6 && rawSample(y, x * 3) == Be16(trns) &&
                    rawSample(y, x * 3 + 1) == Be16(trns + 2) && rawSample(y, x * 3 + 2) == Be16(trns + 4)) {
                    o[3] = 0;
                }
            }
        }
    }
    return pic;
}

std::optional<std::vector<uint8_t>> ReplacePictures(const std::vector<uint8_t>& bytes, const std::vector<PictureEdit>& edits,
                                                    std::string* error, std::string* detail) {
    std::string why;
    std::optional<Tpl> tpl = ParseTpl(bytes.data(), bytes.size(), &why);
    if (!tpl) {
        SetError(error, "the entry is not a GX TPL we can read (" + why + ")");
        return std::nullopt;
    }
    std::string text;
    for (const PictureEdit& e : edits) {
        const size_t count = tpl->images.size();
        if (e.image > count) {
            SetError(error, "image " + std::to_string(e.image) + ": the TPL has " + std::to_string(count) +
                                " images (index " + std::to_string(count) + " appends one)");
            return std::nullopt;
        }
        const bool append = e.image == count;
        Image base = append ? (count ? tpl->images.back() : Image{}) : tpl->images[e.image];
        const uint32_t format = e.format ? *e.format : append ? kC8 : base.format;
        const uint32_t paletteFormat = e.paletteFormat   ? *e.paletteFormat
                                       : !append && base.palette ? base.palette->format
                                                                 : kPaletteRGB5A3;
        Picture picture = e.picture;
        if (e.fitSize) picture = Fit(picture, e.fitSize->first, e.fitSize->second);
        else if (e.fit && !append) picture = Fit(picture, base.width, base.height);
        std::optional<Image> encoded = Encode(picture, format, paletteFormat, &why);
        if (!encoded) {
            SetError(error, "image " + std::to_string(e.image) + " from " + e.label + ": " + why);
            return std::nullopt;
        }
        encoded->wrapS = base.wrapS;
        encoded->wrapT = base.wrapT;
        encoded->minFilter = append && count == 0 ? 1 : base.minFilter;
        encoded->magFilter = append && count == 0 ? 1 : base.magFilter;
        encoded->lodBias = base.lodBias;
        encoded->edgeLod = base.edgeLod;
        encoded->unpacked = base.unpacked;
        if (!text.empty()) text += ", ";
        text += "image " + std::to_string(e.image) + (append ? " (appended)" : "") + ": " + std::to_string(picture.width) +
                " x " + std::to_string(picture.height) + " " + FormatName(format) +
                (IsPaletted(format) ? std::string(" with an ") + PaletteFormatName(paletteFormat) + " palette" : std::string()) +
                " from " + e.label;
        if (!append && (picture.width != base.width || picture.height != base.height)) {
            text += " (was " + std::to_string(base.width) + " x " + std::to_string(base.height) + ")";
        }
        if (append) tpl->images.push_back(std::move(*encoded));
        else tpl->images[e.image] = std::move(*encoded);
    }
    if (detail) *detail = text;
    return WriteTpl(*tpl);
}

Difference Compare(const Picture& a, const Picture& b) {
    Difference d;
    if (a.width != b.width || a.height != b.height || a.rgba.size() != b.rgba.size()) {
        d.mean = -1;
        return d;
    }
    uint64_t sum = 0;
    const size_t n = size_t{a.width} * a.height;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* p = &a.rgba[i * 4];
        const uint8_t* q = &b.rgba[i * 4];
        if (p[3] == 0 && q[3] == 0) continue;
        bool any = false;
        for (int k = 0; k < 4; ++k) {
            const uint32_t x = static_cast<uint32_t>(Diff(p[k], q[k]));
            sum += x;
            d.max = std::max(d.max, x);
            if (x) any = true;
        }
        if (any) ++d.differing;
    }
    d.mean = n ? static_cast<double>(sum) / static_cast<double>(n * 4) : 0;
    return d;
}

}  // namespace mods::gx
