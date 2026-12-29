// button_prompts.cpp - button icons and the game's button prompts (see button_prompts.h).
#include "button_prompts.h"

#include "gx_worker.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <SDL3/SDL_keyboard.h>
#include <dolphin/gx/GXEnum.h>
#include <dolphin/gx/GXTexture.h>
#include <aurora/texture.hpp>
#include <dolphin/pad.h>
// Aurora's PNG reader and GX texel decoder: a label starts from exactly the RGBA aurora would draw.
#include <../lib/gfx/png_io.hpp>
#include <../lib/gfx/texture_convert.hpp>

#include <xxhash.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace ButtonPrompts {
namespace {

using InputMapping::Control;
using InputMapping::HostInput;
using PadMapping::PadInput;

// Below the user's texture_replacements (aurora's directory load uses priority 0).
constexpr int32_t kBundledPriority = -1;

struct Image {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;  // straight alpha
    Image() = default;
    Image(uint32_t w, uint32_t h) : width(w), height(h), rgba(static_cast<size_t>(w) * h * 4) {}
};

Image g_sheet;
std::unordered_map<std::string, Icon> g_icons;
std::string g_setting = "auto";

// The Command Chart glyphs and the help-line glyphs of Treasure's character viewer (C Rotate, Z Costume): 24x24 C4
// textures (vault: references/button-prompt-textures).
struct Glyph {
    const char* texture;
    Control control;  // StickUp stands for the whole control stick, CStickUp for the whole C stick
};
constexpr Glyph kGlyphs[] = {
    {"tex1_24x24_45d73a530136423a_0fb003bf81a12e7a_8.png", Control::A},
    {"tex1_24x24_cf365e4e2b7f631b_2cd828ece160ef47_8.png", Control::B},
    {"tex1_24x24_6ef5c13d0d352905_4f36bde5d6bd0544_8.png", Control::X},
    {"tex1_24x24_e6969393b7c68547_600f9afdbf844c7f_8.png", Control::L},
    {"tex1_24x24_78eaf880e8168fc8_de58e716380c0dbf_8.png", Control::R},
    {"tex1_24x24_7b7e39d2282804af_100702b8978ddb9e_8.png", Control::StickUp},
    {"tex1_24x24_6220f32a95944c1d_6bacbc6a9c73c7a7_8.png", Control::CStickUp},
    {"tex1_24x24_9bf193698aff5477_cc139ae26470b4c6_8.png", Control::Z},
};
constexpr bool IsStick(Control control) { return control == Control::StickUp || control == Control::CStickUp; }

// The one-colour letters the game pulses over the clash icons.
struct Overlay {
    const char* texture;
    Control control;
    std::array<uint8_t, 3> colour;
};
constexpr Overlay kOverlays[] = {
    {"tex1_16x16_fd81aff1b5b73fb1_5.png", Control::B, {0xFF, 0xD6, 0x84}},
    {"tex1_16x16_bc4961957bd7439c_5.png", Control::X, {0xFF, 0x5A, 0x5A}},
    {"tex1_16x16_44c2ae5c4cb38107_5.png", Control::Y, {0x00, 0xFF, 0x94}},
};

// The clash labels: a word and a button in a coloured ring, on a transparent texture. The ring is drawn anew in the shape
// of the button shown (the icon's cutout). Lengths in texels of the game's texture, measured on it.
struct Label {
    const char* texture;
    Control control;
    float ringX, ringY, ringRx, ringRy;  // the inside of the game's own ring, an ellipse
    float x, y, halfWidth, halfHeight;   // room for the new ring
    float aspect;                        // the game draws a texel this much wider than high
    std::array<uint8_t, 3> colour;       // the game's ring
};
constexpr std::array<Label, 3> kLabels{{
    {"tex1_128x64_419385cc4f22437a_5.png", Control::B, 87.0f, 23.0f, 13.0f, 12.5f, 87.0f, 23.0f, 20.0f, 16.5f, 1.12f, {255, 181, 0}},   // Strength
    {"tex1_128x32_1c33faafefc01de2_5.png", Control::Y, 33.5f, 18.5f, 13.0f, 7.4f, 33.5f, 17.5f, 21.0f, 14.0f, 0.91f, {0, 255, 156}},    // Wisdom
    {"tex1_128x64_fe35438c2f0b69c3_5.png", Control::X, 32.0f, 23.0f, 8.4f, 12.5f, 31.0f, 22.5f, 21.0f, 17.0f, 0.93f, {255, 0, 0}},      // Technique
}};
constexpr uint32_t kLabelScale = 4;          // a label is redrawn at four times its size, so the icon stays sharp
// The ring from the button outwards, as high as texels are: a dark gap, the coloured line, a soft dark edge.
constexpr float kRingGap = 1.9f, kRingLine = 2.9f, kRingEdge = 0.8f;
constexpr float kOverlaySize = 0.66f;        // the game draws the pulsing symbols larger than the ring
constexpr float kWideKey = 1.75f;            // the space bar has a wide picture for the clash, squeezed into its cell
constexpr uint8_t kRingInside = 0x10;

struct LabelState {
    std::optional<aurora::texture::TextureSourceKey> key;
    Image original;  // the game's texels, once the clash has loaded them
};
std::array<LabelState, kLabels.size()> g_labels;
std::mutex g_labelMutex;
std::atomic<bool> g_labelsPending{false};
std::atomic<bool> g_dirty{true};

bool g_enabled = false;
std::array<std::optional<Device>, PAD_CHANMAX> g_lastDevice;
std::vector<aurora::texture::ReplacementRegistration> g_registered;
std::vector<Image> g_images;  // aurora keeps a view of the registered bytes
std::string g_shown;          // what the prompts were drawn from

std::optional<std::filesystem::path> FindBundleDirectory()
{
    std::error_code ec;
    if (const auto executableDirectory = RuntimeConfigFile::ExecutableDirectory()) {
        const auto adjacent = *executableDirectory / "button_icons";
        if (std::filesystem::is_directory(adjacent, ec)) return adjacent;
    }
    // A build tree run from the repository without the post-build copy.
    for (auto base = std::filesystem::current_path(ec); !base.empty();) {
        const auto sourceTree = base / "runtime" / "assets" / "button_icons";
        if (std::filesystem::is_directory(sourceTree, ec)) return sourceTree;
        const auto parent = base.parent_path();
        if (parent == base) break;
        base = parent;
    }
    return std::nullopt;
}

bool LoadSheet(const std::filesystem::path& directory)
{
    const auto image = aurora::gfx::png::load_png_file(directory / "icons.png");
    std::ifstream names(directory / "icons.tsv");
    if (!image || !names || image->width != kColumns * kCell ||
        image->data.size() != static_cast<size_t>(image->width) * image->height * 4) {
        return false;
    }
    g_sheet.width = image->width;
    g_sheet.height = image->height;
    g_sheet.rgba.assign(image->data.data(), image->data.data() + image->data.size());
    const uint32_t cells = kColumns * (g_sheet.height / kCell);
    for (std::string line; std::getline(names, line);) {
        const size_t tab = line.find('\t');
        unsigned cell = 0, mask = 0, cutout = 0;
        if (line.empty() || line[0] == '#' || tab == std::string::npos ||
            std::sscanf(line.c_str() + tab, "\t%u\t%u\t%u", &cell, &mask, &cutout) != 3 || cell >= cells || mask >= cells || cutout >= cells) {
            continue;
        }
        g_icons[line.substr(0, tab)] = {static_cast<uint16_t>(cell), static_cast<uint16_t>(mask), static_cast<uint16_t>(cutout)};
    }
    return !g_icons.empty();
}

// ---------------------------------------------------------------------------------------------- drawing

struct Pixel {
    float r = 0, g = 0, b = 0, a = 0;  // premultiplied, 0..1
};

// Average of a sheet cell over a rectangle in cell coordinates (0..kCell).
Pixel SampleCell(uint16_t cell, float x0, float y0, float x1, float y1)
{
    constexpr int kSamples = 4;
    const int originX = cell % kColumns * kCell, originY = cell / kColumns * kCell;
    const auto texel = [&](int x, int y) {
        Pixel p;
        if (x < 0 || y < 0 || x >= static_cast<int>(kCell) || y >= static_cast<int>(kCell)) return p;
        const uint8_t* s = &g_sheet.rgba[(static_cast<size_t>(originY + y) * g_sheet.width + originX + x) * 4];
        p.a = s[3] / 255.0f;
        p.r = s[0] / 255.0f * p.a;
        p.g = s[1] / 255.0f * p.a;
        p.b = s[2] / 255.0f * p.a;
        return p;
    };
    Pixel sum;
    for (int j = 0; j < kSamples; ++j) {
        for (int i = 0; i < kSamples; ++i) {
            const float x = x0 + (x1 - x0) * (i + 0.5f) / kSamples - 0.5f;
            const float y = y0 + (y1 - y0) * (j + 0.5f) / kSamples - 0.5f;
            const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
            const float fx = x - ix, fy = y - iy;
            for (int k = 0; k < 4; ++k) {
                const Pixel t = texel(ix + (k & 1), iy + (k >> 1));
                const float w = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy) / (kSamples * kSamples);
                sum.r += t.r * w; sum.g += t.g * w; sum.b += t.b * w; sum.a += t.a * w;
            }
        }
    }
    return sum;
}

// Lays a sheet cell over the image, scaled into the rectangle. `inside` can keep pixels out.
template <class Inside>
void DrawCell(Image& image, uint16_t cell, float x, float y, float w, float h, Inside inside)
{
    const int right = std::min(static_cast<int>(image.width), static_cast<int>(std::ceil(x + w)));
    const int bottom = std::min(static_cast<int>(image.height), static_cast<int>(std::ceil(y + h)));
    for (int py = std::max(0, static_cast<int>(y)); py < bottom; ++py) {
        for (int px = std::max(0, static_cast<int>(x)); px < right; ++px) {
            if (!inside(px, py)) continue;
            const Pixel src = SampleCell(cell, (px - x) * kCell / w, (py - y) * kCell / h, (px + 1 - x) * kCell / w,
                                         (py + 1 - y) * kCell / h);
            uint8_t* d = &image.rgba[(static_cast<size_t>(py) * image.width + px) * 4];
            const float da = d[3] / 255.0f, oa = src.a + da * (1 - src.a);
            const auto mix = [&](float s, uint8_t v) {
                return oa <= 0 ? uint8_t{0}
                               : static_cast<uint8_t>(std::lround(std::clamp((s + v / 255.0f * da * (1 - src.a)) / oa, 0.0f, 1.0f) * 255));
            };
            d[0] = mix(src.r, d[0]);
            d[1] = mix(src.g, d[1]);
            d[2] = mix(src.b, d[2]);
            d[3] = static_cast<uint8_t>(std::lround(oa * 255));
        }
    }
}
std::string KeyIconName(HostInput input, SDL_Keycode key);
constexpr auto kEverywhere = [](int, int) { return true; };

Icon IconOrNone(const std::string& name)
{
    if (const Icon* icon = Find(name)) return *icon;
    const Icon* none = Find("none");
    return none != nullptr ? *none : Icon{};
}

// One icon, or the four directions of the stick laid out like W over A S D.
Image DrawGlyph(const std::vector<std::string>& names)
{
    if (names.size() == 1) {
        Image image(kCell, kCell);
        DrawCell(image, IconOrNone(names[0]).cell, 0, 0, kCell, kCell, kEverywhere);
        return image;
    }
    constexpr float kSize = 2 * kCell, kKey = kSize * 0.36f, kStep = kSize * 0.32f;
    Image image(2 * kCell, 2 * kCell);
    const float middle = (kSize - kKey) / 2, top = kSize * 0.16f;
    constexpr int kPlace[4][2] = {{0, 0}, {0, 1}, {-1, 1}, {1, 1}};  // up, down, left, right
    for (int i = 0; i < 4; ++i) {
        DrawCell(image, IconOrNone(names[i]).cell, middle + kPlace[i][0] * kStep, top + kPlace[i][1] * kStep, kKey, kKey, kEverywhere);
    }
    return image;
}

Image DrawOverlay(const std::string& name, const std::array<uint8_t, 3>& colour)
{
    Image image(kCell, kCell);
    constexpr float kSize = kCell * kOverlaySize, kMargin = (kCell - kSize) / 2;
    DrawCell(image, IconOrNone(name).mask, kMargin, kMargin, kSize, kSize, kEverywhere);
    for (size_t i = 0; i < image.rgba.size(); i += 4) std::copy_n(colour.data(), 3, &image.rgba[i]);
    return image;
}

// The label without its button: what is left are the texels of the word, its white strokes with their black outline.
Image WordOf(const Label& label, const Image& original)
{
    constexpr float kOutline = 3.3f;
    const int width = static_cast<int>(original.width), height = static_cast<int>(original.height);
    const auto at = [&](int x, int y) { return &original.rgba[(static_cast<size_t>(y) * width + x) * 4]; };
    std::vector<uint8_t> stroke(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const float u = (x + 0.5f - label.ringX) / (label.ringRx + 1), v = (y + 0.5f - label.ringY) / (label.ringRy + 1);
            const uint8_t* p = at(x, y);
            stroke[static_cast<size_t>(y) * width + x] = u * u + v * v > 1 && p[3] > 200 && std::min({p[0], p[1], p[2]}) > 140;
        }
    }
    Image word(original.width, original.height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const uint8_t* p = at(x, y);
            if (p[3] == 0 || std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]}) > 60) continue;  // the ring
            bool keep = false;
            for (int j = std::max(0, y - 3); j <= std::min(height - 1, y + 3) && !keep; ++j) {
                for (int i = std::max(0, x - 3); i <= std::min(width - 1, x + 3) && !keep; ++i) {
                    keep = stroke[static_cast<size_t>(j) * width + i] && (i - x) * (i - x) + (j - y) * (j - y) <= kOutline * kOutline;
                }
            }
            if (keep) std::copy_n(p, 4, &word.rgba[(static_cast<size_t>(y) * width + x) * 4]);
        }
    }
    return word;
}

// Lays an image over another one of kLabelScale times its size, enlarged the way the GPU filters a small texture.
void DrawEnlarged(Image& image, const Image& small)
{
    for (uint32_t y = 0; y < image.height; ++y) {
        for (uint32_t x = 0; x < image.width; ++x) {
            const float u = std::clamp((x + 0.5f) / kLabelScale - 0.5f, 0.0f, small.width - 1.0f);
            const float v = std::clamp((y + 0.5f) / kLabelScale - 0.5f, 0.0f, small.height - 1.0f);
            const uint32_t x0 = static_cast<uint32_t>(u), y0 = static_cast<uint32_t>(v);
            float sum[4] = {};  // premultiplied
            for (uint32_t k = 0; k < 4; ++k) {
                const uint32_t px = std::min(x0 + (k & 1), small.width - 1), py = std::min(y0 + (k >> 1), small.height - 1);
                const uint8_t* p = &small.rgba[(static_cast<size_t>(py) * small.width + px) * 4];
                const float a = p[3] / 255.0f * ((k & 1) ? u - x0 : 1 - (u - x0)) * ((k >> 1) ? v - y0 : 1 - (v - y0));
                for (int c = 0; c < 3; ++c) sum[c] += p[c] * a;
                sum[3] += a;
            }
            if (sum[3] <= 0) continue;
            uint8_t* d = &image.rgba[(static_cast<size_t>(y) * image.width + x) * 4];
            const float under = d[3] / 255.0f * (1 - sum[3]), alpha = sum[3] + under;
            for (int c = 0; c < 3; ++c) d[c] = static_cast<uint8_t>(std::lround(std::min(255.0f, (sum[c] + d[c] * under) / alpha)));
            d[3] = static_cast<uint8_t>(std::lround(std::min(1.0f, alpha) * 255));
        }
    }
}

// Fills the cutout of an icon, whose cell lies in the rectangle, and draws the ring around it.
void DrawRing(Image& image, const Label& label, uint16_t cutout, float x, float y, float w, float h)
{
    const int width = static_cast<int>(image.width), height = static_cast<int>(image.height);
    // Only around the cell: this runs while the game does.
    constexpr float kReach = kRingGap + kRingLine + kRingEdge;
    const int margin = static_cast<int>(kReach * kLabelScale / label.aspect) + 2;
    const int left = std::max(0, static_cast<int>(x) - margin), right = std::min(width, static_cast<int>(x + w) + margin);
    const int top = std::max(0, static_cast<int>(y) - margin), bottom = std::min(height, static_cast<int>(y + h) + margin);
    std::vector<uint8_t> inside(static_cast<size_t>(width) * height);
    const auto isInside = [&](int px, int py) { return px >= 0 && py >= 0 && px < width && py < height && inside[static_cast<size_t>(py) * width + px]; };
    for (int py = top; py < bottom; ++py) {
        for (int px = left; px < right; ++px) {
            const float u = (px + 0.5f - x) * kCell / w, v = (py + 0.5f - y) * kCell / h;
            if (u < 0 || v < 0 || u >= kCell || v >= kCell) continue;
            inside[static_cast<size_t>(py) * width + px] = SampleCell(cutout, u - 0.1f, v - 0.1f, u + 0.1f, v + 0.1f).a > 0.5f;
        }
    }
    std::vector<std::pair<int, int>> border;
    for (int py = top; py < bottom; ++py) {
        for (int px = left; px < right; ++px) {
            if (isInside(px, py) && !(isInside(px - 1, py) && isInside(px + 1, py) && isInside(px, py - 1) && isInside(px, py + 1))) border.emplace_back(px, py);
        }
    }
    // Distances in texel heights: the game stretches the texture, and the ring has to be even on the screen.
    const auto step = [](float value) { return std::clamp(value * kLabelScale + 0.5f, 0.0f, 1.0f); };
    for (int py = top; py < bottom; ++py) {
        for (int px = left; px < right; ++px) {
            float distance = 0;
            if (!isInside(px, py)) {
                float nearest = 1e9f;
                for (const auto& [bx, by] : border) {
                    const float dx = (bx - px) * label.aspect, dy = static_cast<float>(by - py);
                    nearest = std::min(nearest, dx * dx + dy * dy);
                }
                distance = std::sqrt(nearest) / kLabelScale;
            }
            if (distance >= kReach) continue;
            const float line = step(distance - kRingGap) * step(kRingGap + kRingLine - distance);
            uint8_t* d = &image.rgba[(static_cast<size_t>(py) * width + px) * 4];
            const float base = distance > kRingGap + kRingLine ? 0.0f : static_cast<float>(kRingInside);
            for (int c = 0; c < 3; ++c) d[c] = static_cast<uint8_t>(std::lround(base + (label.colour[c] - base) * line));
            d[3] = static_cast<uint8_t>(std::lround(255 * std::clamp((kReach - distance) / kRingEdge, 0.0f, 1.0f)));
        }
    }
}

Image DrawLabel(const Label& label, const Image& original, const std::string& name)
{
    Image image(original.width * kLabelScale, original.height * kLabelScale);
    std::string picture = name;
    if (const std::string wide = name + " wide"; Find(wide) != nullptr) picture = wide;
    const float stretch = picture == name ? 1.0f : kWideKey;
    const Icon icon = IconOrNone(picture);
    // The box of the button in its cell.
    float left = kCell, top = kCell, right = 0, bottom = 0;
    for (uint32_t y = 0; y < kCell; ++y) {
        for (uint32_t x = 0; x < kCell; ++x) {
            const size_t row = icon.cutout / kColumns * kCell + y, column = icon.cutout % kColumns * kCell + x;
            if (g_sheet.rgba[(row * g_sheet.width + column) * 4 + 3] < 128) continue;
            left = std::min<float>(left, x); right = std::max<float>(right, x + 1);
            top = std::min<float>(top, y); bottom = std::max<float>(bottom, y + 1);
        }
    }
    if (right > left) {
        constexpr float kRing = kRingGap + kRingLine + kRingEdge;
        // Texels per cell unit: as large as the room for the ring allows.
        const float scale = std::min(2 * (label.halfHeight - kRing) / (bottom - top),
                                     2 * (label.halfWidth * label.aspect - kRing) / ((right - left) * stretch)) * kLabelScale;
        const float h = kCell * scale, w = h * stretch / label.aspect;
        const float x = label.x * kLabelScale - (left + right) / 2 / kCell * w, y = label.y * kLabelScale - (top + bottom) / 2 / kCell * h;
        DrawRing(image, label, icon.cutout, x, y, w, h);
        DrawCell(image, icon.cell, x, y, w, h, kEverywhere);
    }
    DrawEnlarged(image, WordOf(label, original));
    return image;
}

// ---------------------------------------------------------------------------------------------- which icon

// The device and port the prompts follow.
struct Source {
    Device device = Device::Keyboard;
    uint32_t port = 0;
    std::string style;  // Gamepad: the icon family
};

Source CurrentSource()
{
    Source source;
    const auto hasPad = [](uint32_t port) { return PADGetName(port) != nullptr; };
    const int keyboardPort = InputMapping::Port();
    if (g_setting == "keyboard") {
        source.port = static_cast<uint32_t>(std::max(keyboardPort, 0));
        return source;
    }
    const bool wantsPad = g_setting == "xbox" || g_setting == "playstation" || g_setting == "switch" || g_setting == "steam";
    std::optional<uint32_t> port;
    for (uint32_t p = 0; p < PAD_CHANMAX && !port; ++p) {
        if (hasPad(p) || (!wantsPad && static_cast<int>(p) == keyboardPort)) port = p;
    }
    source.port = port.value_or(0);
    const bool pad = hasPad(source.port), keyboard = static_cast<int>(source.port) == keyboardPort;
    // Before anything was used, a plugged-in gamepad wins over the keyboard every PC has.
    source.device = wantsPad || (pad && (!keyboard || g_lastDevice[source.port].value_or(Device::Gamepad) == Device::Gamepad))
                        ? Device::Gamepad : Device::Keyboard;
    if (source.device == Device::Gamepad) {
        source.style = pad ? PadMapping::IconStyle(source.port) : "xbox";
        // A fixed family keeps the exact model when the pad belongs to it.
        if (g_setting == "xbox" && source.style.rfind("xbox", 0) != 0) source.style = "xbox";
        if (g_setting == "playstation" && source.style.rfind("ps", 0) != 0) source.style = "ps4";
        if (g_setting == "switch" && source.style.rfind("switch", 0) != 0) source.style = "switch";
        if (g_setting == "steam" && source.style.rfind("steam", 0) != 0) source.style = "steam2";
    }
    return source;
}

// The layout of a gamepad nobody has plugged in (a fixed family without a pad): aurora's default for that family.
PadInput UnpluggedPadInput(std::string_view style, Control control)
{
    const bool xbox = style.rfind("xbox", 0) == 0;
    const auto button = [](int b) { return PadInput{PadInput::Kind::Button, b, false}; };
    const auto axis = [](int a, bool negative = false) { return PadInput{PadInput::Kind::Axis, a, negative}; };
    switch (control) {
    case Control::A: return button(SDL_GAMEPAD_BUTTON_SOUTH);
    case Control::B: return button(xbox ? SDL_GAMEPAD_BUTTON_WEST : SDL_GAMEPAD_BUTTON_EAST);
    case Control::X: return button(xbox ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_WEST);
    case Control::Y: return button(SDL_GAMEPAD_BUTTON_NORTH);
    case Control::L: return axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    case Control::R: return axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    case Control::StickUp: return axis(SDL_GAMEPAD_AXIS_LEFTY, true);
    case Control::StickDown: return axis(SDL_GAMEPAD_AXIS_LEFTY);
    case Control::StickLeft: return axis(SDL_GAMEPAD_AXIS_LEFTX, true);
    case Control::StickRight: return axis(SDL_GAMEPAD_AXIS_LEFTX);
    case Control::Z: return button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    case Control::CStickUp: return axis(SDL_GAMEPAD_AXIS_RIGHTY, true);
    case Control::CStickDown: return axis(SDL_GAMEPAD_AXIS_RIGHTY);
    case Control::CStickLeft: return axis(SDL_GAMEPAD_AXIS_RIGHTX, true);
    case Control::CStickRight: return axis(SDL_GAMEPAD_AXIS_RIGHTX);
    default: return {};
    }
}

std::string ControlIcon(const Source& source, Control control)
{
    if (source.device == Device::Keyboard) {
        for (const HostInput input : InputMapping::Get()[static_cast<size_t>(control)]) {
            if (input) return IconName(input);
        }
        return "none";
    }
    const bool pad = PADGetName(source.port) != nullptr;
    return IconName(source.style, pad ? PadMapping::Get(source.port, control) : UnpluggedPadInput(source.style, control));
}

// The icons that stand for a control, or nothing to keep the game's art.
std::vector<std::string> PromptIcons(const Source& source, Control control)
{
    constexpr Control kStick[] = {Control::StickUp, Control::StickDown, Control::StickLeft, Control::StickRight};
    constexpr Control kCStick[] = {Control::CStickUp, Control::CStickDown, Control::CStickLeft, Control::CStickRight};
    const bool gameCube = source.device == Device::Gamepad && source.style == "gc";
    if (!IsStick(control)) {
        const std::string icon = ControlIcon(source, control);
        if (gameCube && icon == GameCubeIconName(control)) return {};
        return {icon};
    }
    // The game's own stick on a GameCube controller: the left one for the control stick, the right one for the C stick.
    const char* const ownSide = control == Control::StickUp ? "left" : "right";
    std::vector<std::string> icons;
    for (const Control direction : control == Control::StickUp ? kStick : kCStick) icons.push_back(ControlIcon(source, direction));
    if (source.device == Device::Gamepad) {
        // All four directions of one stick: the picture of that stick.
        for (const std::string side : {"left", "right"}) {
            for (const std::string family : {"pad ", "gc ", "switchmini ", "steam1 "}) {
                const std::string stick = family + side;
                if (icons == std::vector<std::string>{stick + "y-", stick + "y+", stick + "x-", stick + "x+"}) {
                    if (gameCube && side == ownSide) return {};
                    return {stick + "stick*"};
                }
            }
        }
    }
    return icons;
}

} // namespace

// ---------------------------------------------------------------------------------------------- names

const Icon* Find(std::string_view name)
{
    const auto it = g_icons.find(std::string(name));
    return it != g_icons.end() ? &it->second : nullptr;
}

std::string IconName(HostInput input)
{
    if (!input) return "none";
    if (input.kind != HostInput::Kind::Key) return InputMapping::InputName(input);
    return KeyIconName(input, SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(input.code), SDL_KMOD_NONE, false));
}

namespace {

// `key` is what the key types on the keyboard layout: Z on a QWERTZ keyboard where a QWERTY one has Y.
std::string KeyIconName(HostInput input, SDL_Keycode key)
{
    const auto character = [](uint32_t code) {
        char name[16];
        std::snprintf(name, sizeof(name), "Char %04X", code);
        return std::string(name);
    };
    const std::string scancodeName = InputMapping::InputName(input);
    const bool keypad = scancodeName.rfind("Keypad", 0) == 0;
    if (!keypad && key > 0x20 && key != 0x7F && (key & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)) == 0) {
        uint32_t upper = key;
        if ((key >= 'a' && key <= 'z') || (key >= 0xE0 && key <= 0xFE && key != 0xF7)) upper = key - 0x20;
        else if (key >= 0x100 && key < 0x10000) upper = static_cast<uint32_t>(std::towupper(static_cast<wint_t>(key)));
        for (const uint32_t code : {upper, static_cast<uint32_t>(key)}) {
            if (std::string name = character(code); Find(name) != nullptr) return name;
        }
    }
    if (std::string name = "Key " + scancodeName; Find(name) != nullptr) return name;
    if (scancodeName.size() == 1) return character(static_cast<unsigned char>(scancodeName[0]));
    return "Key";
}

// OPGA_TEST_ICONS=1 (tools/controls-check.mjs icons): logs the icon of every key on the US, the German and the active
// layout, and of every button and axis of every controller family.
void LogEveryIcon()
{
    const auto log = [](const std::string& what, const std::string& icon) {
        RT_LOG(RT_TAG_GX) << "icon-test " << what << " = " << icon << (Find(icon) != nullptr ? "" : " (no picture)") << std::endl;
    };
    // The keys of a German keyboard that type something else than the US one.
    const std::unordered_map<int, SDL_Keycode> german{
        {SDL_SCANCODE_Y, 'z'}, {SDL_SCANCODE_Z, 'y'}, {SDL_SCANCODE_LEFTBRACKET, 0xFC}, {SDL_SCANCODE_SEMICOLON, 0xF6},
        {SDL_SCANCODE_APOSTROPHE, 0xE4}, {SDL_SCANCODE_MINUS, 0xDF}, {SDL_SCANCODE_EQUALS, 0xB4}, {SDL_SCANCODE_GRAVE, '^'},
        {SDL_SCANCODE_RIGHTBRACKET, '+'}, {SDL_SCANCODE_BACKSLASH, '#'}, {SDL_SCANCODE_SLASH, '-'}, {SDL_SCANCODE_NONUSBACKSLASH, '<'}};
    for (int code = SDL_SCANCODE_A; code <= SDL_SCANCODE_RGUI; ++code) {
        const HostInput input{HostInput::Kind::Key, code};
        const std::string name = InputMapping::InputName(input);
        if (code > SDL_SCANCODE_APPLICATION && code < SDL_SCANCODE_LCTRL) continue;
        // SDL names the printable keys after the US layout.
        const SDL_Keycode us = name.size() == 1 ? static_cast<SDL_Keycode>(std::tolower(static_cast<unsigned char>(name[0]))) : SDLK_UNKNOWN;
        const auto other = german.find(code);
        log("us " + name, KeyIconName(input, us));
        log("de " + name, KeyIconName(input, other != german.end() ? other->second : us));
        log("active " + name, IconName(input));
    }
    for (int button = 1; button <= 5; ++button) log("mouse " + std::to_string(button), IconName(HostInput{HostInput::Kind::MouseButton, button}));
    for (int direction = 0; direction < 4; ++direction) log("wheel " + std::to_string(direction), IconName(HostInput{HostInput::Kind::Wheel, direction}));
    for (const char* style : {"xbox360", "xbox", "ps3", "ps4", "ps5", "gc", "switch", "switch2", "switchpair", "switchleft", "switchright", "steam1", "steam2"}) {
        for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; ++button) {
            const PadInput input{PadInput::Kind::Button, button, false};
            log(std::string(style) + " " + PadMapping::InputName(input), IconName(style, input));
        }
        for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis) {
            for (const bool negative : {false, true}) {
                if (negative && axis >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER) continue;
                const PadInput input{PadInput::Kind::Axis, axis, negative};
                log(std::string(style) + " " + PadMapping::InputName(input), IconName(style, input));
            }
        }
    }
    // What SDL's own drivers give the real pads, asked for with the GUID such a driver makes (the emulated pads of
    // virtual_pads.cpp bypass this table).
    struct Real { const char* style; uint16_t vendor, product; uint8_t subtype; };
    for (const Real& real : {Real{"switch", 0x057E, 0x2009, 3}, Real{"switchleft", 0x057E, 0x2006, 1}, Real{"switchright", 0x057E, 0x2007, 2},
                             Real{"switchpair", 0x057E, 0x2008, 0}, Real{"switch2", 0x057E, 0x2069, 0}, Real{"switchleft", 0x057E, 0x2067, 0},
                             Real{"switchright", 0x057E, 0x2066, 0}, Real{"switch2", 0x057E, 0x2068, 0}, Real{"steam1", 0x28DE, 0x1102, 0},
                             Real{"steam1", 0x28DE, 0x1142, 0}, Real{"steam2", 0x28DE, 0x1302, 0}, Real{"steam2", 0x28DE, 0x1303, 0},
                             Real{"steam2", 0x28DE, 0x1304, 0}, Real{"steam2", 0x28DE, 0x1205, 0}}) {
        SDL_GUID guid{};
        const uint16_t words[] = {0x03, 0, real.vendor, 0, real.product, 0, 0};
        for (size_t i = 0; i < std::size(words); ++i) {
            guid.data[2 * i] = static_cast<Uint8>(words[i]);
            guid.data[2 * i + 1] = static_cast<Uint8>(words[i] >> 8);
        }
        guid.data[14] = 'h';
        guid.data[15] = real.subtype;
        char* mapping = SDL_GetGamepadMappingForGUID(guid);
        char id[16];
        std::snprintf(id, sizeof(id), "%04x:%04x", real.vendor, real.product);
        RT_LOG(RT_TAG_GX) << "real-pad " << real.style << " " << id << " = " << (mapping != nullptr ? mapping : "") << std::endl;
        SDL_free(mapping);
    }
    for (size_t c = 0; c < InputMapping::kControlCount; ++c) {
        log(std::string("control ") + InputMapping::ControlConfigKey(static_cast<Control>(c)), GameCubeIconName(static_cast<Control>(c)));
    }
}

} // namespace

std::string IconName(std::string_view style, PadInput input)
{
    if (!input) return "none";
    const std::string button = PadMapping::InputName(input);
    // From the model to its family to the pictures all pads share.
    std::vector<std::string> families{std::string(style)};
    if (style == "switchleft" || style == "switchright") families.push_back("switchmini");
    for (const char* family : {"xbox", "ps", "switch"}) {
        if (style.rfind(family, 0) == 0) families.push_back(family);
    }
    families.push_back("pad");
    for (const std::string& f : families) {
        if (std::string name = f + " " + button; Find(name) != nullptr) return name;
    }
    return "none";
}

std::string GameCubeIconName(Control control)
{
    // SDL names a button by its place: on a GameCube controller east is X and west is B.
    constexpr const char* kNames[InputMapping::kControlCount] = {
        "gc a", "gc x", "gc b", "gc y", "gc rightshoulder", "gc lefttrigger", "gc righttrigger", "gc start",
        "pad dpup", "pad dpdown", "pad dpleft", "pad dpright",
        "gc lefty-", "gc lefty+", "gc leftx-", "gc leftx+", "gc righty-", "gc righty+", "gc rightx-", "gc rightx+",
    };
    return kNames[static_cast<size_t>(control)];
}

std::span<const uint8_t> Sheet(uint32_t& width, uint32_t& height)
{
    width = g_sheet.width;
    height = g_sheet.height;
    return g_sheet.rgba;
}

// ---------------------------------------------------------------------------------------------- the game's prompts

void Initialize()
{
    g_setting = RuntimeConfigFile::ButtonPrompts();
    const auto bundle = FindBundleDirectory();
    if (!bundle || !LoadSheet(*bundle)) {
        RT_LOG(RT_TAG_GX) << "button_prompts: no usable button_icons folder beside the game; the GameCube button art stays"
                          << std::endl;
        return;
    }
    g_enabled = RuntimeConfigFile::KeyboardPrompts();
    RT_LOG(RT_TAG_GX) << "button_prompts: " << g_icons.size() << " icons, "
                      << (g_enabled ? g_setting : "off ([video] keyboard_prompts = false)") << std::endl;
    if (const char* test = std::getenv("OPGA_TEST_ICONS"); test != nullptr && *test == '1') LogEveryIcon();
    if (!g_enabled) return;
    for (size_t i = 0; i < kLabels.size(); ++i) {
        g_labels[i].key = aurora::texture::parse_replacement_filename(kLabels[i].texture);
    }
    g_labelsPending.store(true, std::memory_order_release);
}

void NoteTexture(const void* data, uint32_t width, uint32_t height, uint32_t format)
{
    if (data == nullptr || width != 128 || !g_labelsPending.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_labelMutex);
    std::optional<uint64_t> hash;
    for (size_t i = 0; i < g_labels.size(); ++i) {
        LabelState& label = g_labels[i];
        if (!label.key || !label.original.rgba.empty() || label.key->height != height || label.key->format != format) continue;
        const uint32_t size = GXGetTexBufferSize(static_cast<u16>(width), static_cast<u16>(height), format, GX_FALSE, 0);
        // aurora's source key: XXH64 of the base level as the game stored it (texture_replacement.cpp).
        if (!hash) hash = XXH64(data, size, 0);
        if (*hash != label.key->textureHash) continue;
        const auto decoded = aurora::gfx::convert_texture(format, width, height, 1, {static_cast<const uint8_t*>(data), size});
        const size_t bytes = static_cast<size_t>(width) * height * 4;
        if (decoded.format != wgpu::TextureFormat::RGBA8Unorm || decoded.data.size() < bytes) {
            RT_LOG(RT_TAG_GX) << "button_prompts: " << kLabels[i].texture << " is not decoded to RGBA8; left as it is" << std::endl;
            label.key.reset();
            continue;
        }
        label.original = Image(width, height);
        std::copy_n(decoded.data.data(), bytes, label.original.rgba.data());
        g_dirty.store(true, std::memory_order_release);
        RT_LOG(RT_TAG_GX) << "button_prompts: clash label " << kLabels[i].texture << " loaded" << std::endl;
    }
    if (std::all_of(g_labels.begin(), g_labels.end(), [](const LabelState& l) { return !l.key || !l.original.rgba.empty(); })) {
        g_labelsPending.store(false, std::memory_order_release);
    }
}

void NoteUse(uint32_t port, Device device)
{
    if (port < g_lastDevice.size()) g_lastDevice[port] = device;
}

std::string Setting() { return g_setting; }

void SetSetting(const std::string& value)
{
    g_setting = value;
    RuntimeConfigFile::SetButtonPrompts(value);
}

void Update()
{
    if (!g_enabled) return;
    // The icons every prompt needs now, as text: nothing is redrawn while it stays the same.
    const Source source = CurrentSource();
    const bool gameArt = g_setting == "gamecube";
    const auto icons = [&](Control control) { return gameArt ? std::vector<std::string>{} : PromptIcons(source, control); };
    std::string shown;
    for (const Control control : {Control::A, Control::B, Control::X, Control::Y, Control::Z, Control::L, Control::R, Control::StickUp,
                                  Control::CStickUp}) {
        const char* name = control == Control::StickUp ? "stick" : control == Control::CStickUp ? "C stick" : InputMapping::ControlName(control);
        shown += std::string(shown.empty() ? "" : ", ") + name + "=";
        const auto names = icons(control);
        if (names.empty()) shown += "game";
        for (size_t i = 0; i < names.size(); ++i) shown += (i != 0 ? "/" : "") + names[i];
    }
    const bool dirty = g_dirty.exchange(false, std::memory_order_acq_rel);
    if (shown == g_shown && !dirty) return;
    if (shown != g_shown) {
        RT_LOG(RT_TAG_GX) << "button_prompts: port " << source.port << " "
                          << (gameArt ? "game art" : source.device == Device::Keyboard ? "keyboard" : source.style) << ": " << shown << std::endl;
    }
    g_shown = shown;

    const auto started = std::chrono::steady_clock::now();
    std::vector<Image> images;
    std::vector<aurora::texture::ReplacementRegistration> registered;
    const auto show = [&](const char* texture, Image image) {
        const auto key = aurora::texture::parse_replacement_filename(texture);
        if (!key) return;
        images.push_back(std::move(image));
        const Image& stored = images.back();
        registered.push_back(aurora::texture::register_replacement(
            *key, aurora::texture::RawTextureReplacement{.bytes = stored.rgba, .width = stored.width, .height = stored.height,
                                                         .mipCount = 1, .gxFormat = GX_TF_RGBA8_PC, .label = texture},
            {.priority = kBundledPriority}));
    };
    GX_SYNC_INLINE();
    aurora::texture::unregister_replacements(g_registered);
    for (const Glyph& glyph : kGlyphs) {
        if (const auto names = icons(glyph.control); !names.empty()) show(glyph.texture, DrawGlyph(names));
    }
    for (const Overlay& overlay : kOverlays) {
        if (const auto names = icons(overlay.control); !names.empty()) show(overlay.texture, DrawOverlay(names[0], overlay.colour));
    }
    {
        std::lock_guard<std::mutex> lock(g_labelMutex);
        for (size_t i = 0; i < kLabels.size(); ++i) {
            if (g_labels[i].original.rgba.empty()) continue;
            if (const auto names = icons(kLabels[i].control); !names.empty()) {
                show(kLabels[i].texture, DrawLabel(kLabels[i], g_labels[i].original, names[0]));
            }
        }
    }
    g_registered = std::move(registered);
    g_images = std::move(images);
    RT_LOG(RT_TAG_GX) << "button_prompts: " << g_images.size() << " pictures drawn in "
                      << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() << " ms" << std::endl;
}

} // namespace ButtonPrompts
