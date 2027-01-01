// WAV in, CRI ADX out (runtime/include/mods/adx_encoder.h).
#include "mods/adx_encoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>

namespace mods::sound {
namespace {

uint16_t Le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t Le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
void PutLe16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v));
    out.push_back(static_cast<uint8_t>(v >> 8));
}
void PutLe32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void SetBe16(std::vector<uint8_t>& out, size_t at, uint16_t v) {
    out[at] = static_cast<uint8_t>(v >> 8);
    out[at + 1] = static_cast<uint8_t>(v);
}
void SetBe32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) out[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}
int16_t Clamp16(int64_t v) {
    return static_cast<int16_t>(std::clamp<int64_t>(v, -32768, 32767));
}
bool Fail(std::string* error, const std::string& text) {
    if (error) *error = text;
    return false;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------- WAV

std::optional<Pcm> ReadWav(const uint8_t* data, size_t size, std::string* error) {
    if (size < 12 || std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) {
        Fail(error, "not a RIFF WAVE file");
        return std::nullopt;
    }
    bool haveFormat = false;
    uint16_t format = 0, channels = 0, bits = 0, blockAlign = 0;
    uint32_t rate = 0;
    size_t at = 12;
    while (at + 8 <= size) {
        const uint8_t* chunk = data + at;
        const uint32_t length = Le32(chunk + 4);
        const size_t body = at + 8;
        if (length > size - body) {
            // A truncated last chunk: a data chunk is read up to the end of the file, anything else is an error.
            if (std::memcmp(chunk, "data", 4) != 0) {
                Fail(error, "chunk '" + std::string(reinterpret_cast<const char*>(chunk), 4) + "' runs past the end");
                return std::nullopt;
            }
        }
        const size_t have = std::min<size_t>(length, size - body);
        if (std::memcmp(chunk, "fmt ", 4) == 0) {
            if (have < 16) {
                Fail(error, "the fmt chunk is shorter than 16 bytes");
                return std::nullopt;
            }
            format = Le16(data + body);
            channels = Le16(data + body + 2);
            rate = Le32(data + body + 4);
            blockAlign = Le16(data + body + 12);
            bits = Le16(data + body + 14);
            if (format == 0xFFFE && have >= 26) format = Le16(data + body + 24);  // WAVE_FORMAT_EXTENSIBLE: the sub-format
            haveFormat = true;
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            if (!haveFormat) {
                Fail(error, "the data chunk comes before the fmt chunk");
                return std::nullopt;
            }
            if (format != 1 || bits != 16) {
                Fail(error, "format " + std::to_string(format) + ", " + std::to_string(bits) +
                                " bits: only 16-bit PCM WAV is read (FLAC and OGG come later)");
                return std::nullopt;
            }
            if (channels != 1 && channels != 2) {
                Fail(error, std::to_string(channels) + " channels: only mono and stereo are read");
                return std::nullopt;
            }
            if (rate < 1000 || rate > 384000) {
                Fail(error, "sample rate " + std::to_string(rate) + " Hz is out of range (1000 to 384000)");
                return std::nullopt;
            }
            if (blockAlign != channels * 2) {
                Fail(error, "block align " + std::to_string(blockAlign) + " does not match " + std::to_string(channels) +
                                " 16-bit channels");
                return std::nullopt;
            }
            Pcm pcm;
            pcm.rate = rate;
            pcm.channels = channels;
            const size_t count = have / 2 / channels * channels;
            pcm.samples.resize(count);
            for (size_t i = 0; i < count; ++i) pcm.samples[i] = static_cast<int16_t>(Le16(data + body + 2 * i));
            if (pcm.samples.empty()) {
                Fail(error, "the data chunk holds no samples");
                return std::nullopt;
            }
            return pcm;
        }
        at = body + length + (length & 1u);
    }
    Fail(error, haveFormat ? "no data chunk" : "no fmt chunk");
    return std::nullopt;
}

std::optional<Pcm> ReadWavFile(const std::filesystem::path& path, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        Fail(error, "cannot be opened");
        return std::nullopt;
    }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return ReadWav(bytes.data(), bytes.size(), error);
}

std::vector<uint8_t> WriteWav(const Pcm& pcm) {
    std::vector<uint8_t> out;
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.samples.size() * 2);
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    PutLe32(out, 36 + dataBytes);
    out.insert(out.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    PutLe32(out, 16);
    PutLe16(out, 1);
    PutLe16(out, pcm.channels);
    PutLe32(out, pcm.rate);
    PutLe32(out, pcm.rate * pcm.channels * 2u);
    PutLe16(out, static_cast<uint16_t>(pcm.channels * 2));
    PutLe16(out, 16);
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    PutLe32(out, dataBytes);
    for (int16_t s : pcm.samples) PutLe16(out, static_cast<uint16_t>(s));
    return out;
}

// ------------------------------------------------------------------------------------------------ resample and remix

Pcm Resample(const Pcm& in, uint32_t rate) {
    if (in.rate == rate || in.channels == 0 || in.samples.empty()) {
        Pcm same = in;
        same.rate = in.rate == 0 ? rate : in.rate;
        return same;
    }
    constexpr int kTaps = 32;  // a side
    const double ratio = static_cast<double>(in.rate) / rate;  // input samples per output sample
    const double cutoff = 0.95 * std::min(1.0, 1.0 / ratio);   // of the input's Nyquist
    const size_t inFrames = in.Frames();
    const size_t outFrames = static_cast<size_t>(std::llround(static_cast<double>(inFrames) / ratio));
    const double halfWidth = kTaps / cutoff;  // the kernel's reach in input samples
    Pcm out;
    out.rate = rate;
    out.channels = in.channels;
    out.samples.resize(outFrames * in.channels);
    constexpr double kPi = 3.14159265358979323846;
    std::vector<double> weights;
    for (size_t o = 0; o < outFrames; ++o) {
        const double center = o * ratio;
        const int64_t first = static_cast<int64_t>(std::ceil(center - halfWidth));
        const int64_t last = static_cast<int64_t>(std::floor(center + halfWidth));
        weights.assign(static_cast<size_t>(last - first + 1), 0.0);
        double sum = 0.0;
        for (int64_t i = first; i <= last; ++i) {
            const double t = (i - center) * cutoff;  // in output-band samples
            const double sinc = std::fabs(t) < 1e-12 ? 1.0 : std::sin(kPi * t) / (kPi * t);
            const double w = (static_cast<double>(i) - center) / halfWidth;  // -1..1
            const double window = 0.42 + 0.5 * std::cos(kPi * w) + 0.08 * std::cos(2.0 * kPi * w);
            const double weight = std::fabs(w) >= 1.0 ? 0.0 : sinc * window;
            weights[static_cast<size_t>(i - first)] = weight;
            sum += weight;
        }
        for (uint16_t c = 0; c < in.channels; ++c) {
            double acc = 0.0;
            for (int64_t i = first; i <= last; ++i) {
                if (i < 0 || i >= static_cast<int64_t>(inFrames)) continue;
                acc += weights[static_cast<size_t>(i - first)] * in.samples[static_cast<size_t>(i) * in.channels + c];
            }
            // Normalized by the full kernel's sum, so the edges fade instead of jumping.
            out.samples[o * in.channels + c] = Clamp16(std::llround(sum != 0.0 ? acc / sum : 0.0));
        }
    }
    return out;
}

Pcm Remix(const Pcm& in, uint16_t channels) {
    if (in.channels == channels || (channels != 1 && channels != 2) || (in.channels != 1 && in.channels != 2)) return in;
    Pcm out;
    out.rate = in.rate;
    out.channels = channels;
    const size_t frames = in.Frames();
    out.samples.resize(frames * channels);
    for (size_t f = 0; f < frames; ++f) {
        if (channels == 2) {
            out.samples[2 * f] = out.samples[2 * f + 1] = in.samples[f];
        } else {
            const int32_t sum = in.samples[2 * f] + in.samples[2 * f + 1];
            out.samples[f] = static_cast<int16_t>(sum >= 0 ? sum / 2 : -((-sum) / 2));
        }
    }
    return out;
}

void ApplyGain(Pcm& pcm, double gain) {
    if (gain == 1.0) return;
    for (int16_t& s : pcm.samples) s = Clamp16(std::llround(s * gain));
}

// ---------------------------------------------------------------------------------------------------------------- ADX

AdxCoefficients Coefficients(uint16_t cutoff, uint32_t rate) {
    // ADX_GetCoefficient 802A1CB8, in single precision as the game computes it: the constants 2*pi (float), 1.0f,
    // 4096.0f, 2.0f; cos in double, rounded to float; fctiwz (truncation) at the end.
    const float twoPi = 6.2831855f;
    const float x = (twoPi * static_cast<float>(cutoff)) / static_cast<float>(rate);
    const float cs = static_cast<float>(std::cos(static_cast<double>(x)));
    const float s2 = static_cast<float>(std::sqrt(2.0));
    const float a = s2 - cs;
    const float b = s2 - 1.0f;
    const float d = (a + b) * (a - b);
    const float sd = d > 0.0f ? static_cast<float>(std::sqrt(static_cast<double>(d))) : 0.0f;
    const float c = (a - sd) / b;
    AdxCoefficients out;
    out.c1 = static_cast<int32_t>(4096.0f * (2.0f * c));
    out.c2 = static_cast<int32_t>(4096.0f * ((-c) * c));
    return out;
}

namespace {

// One channel's 32 samples into an 18-byte frame; `h1`, `h2` are the decoder's history and become the new one.
void EncodeFrame(const int16_t* in, size_t stride, size_t count, const AdxCoefficients& k, int32_t& h1, int32_t& h2,
                 uint8_t* out) {
    int32_t x[kAdxFrameSamples] = {};
    for (size_t i = 0; i < count; ++i) x[i] = in[i * stride];
    // The open-loop residual gives the first scale; the closed loop picks the best of the candidates around it.
    int64_t peak = 0;
    {
        int32_t p1 = h1, p2 = h2;
        for (uint32_t i = 0; i < kAdxFrameSamples; ++i) {
            const int32_t predicted = (k.c1 * p1 + k.c2 * p2) >> 12;
            peak = std::max<int64_t>(peak, std::llabs(static_cast<int64_t>(x[i]) - predicted));
            p2 = p1;
            p1 = x[i];
        }
    }
    const double base = std::max(1.0, static_cast<double>(peak) / 7.0);
    static constexpr double kTries[] = {0.55, 0.65, 0.75, 0.85, 0.92, 1.0, 1.08, 1.2, 1.35};
    int64_t bestError = std::numeric_limits<int64_t>::max();
    int32_t bestScale = 1;
    uint8_t bestNibbles[kAdxFrameSamples] = {};
    int32_t bestH1 = h1, bestH2 = h2;
    int32_t lastScale = -1;
    for (double t : kTries) {
        const int32_t scale = std::clamp(static_cast<int32_t>(std::ceil(base * t)), 1, 0x2000);
        if (scale == lastScale) continue;
        lastScale = scale;
        int32_t p1 = h1, p2 = h2;
        int64_t error = 0;
        uint8_t nibbles[kAdxFrameSamples];
        for (uint32_t i = 0; i < kAdxFrameSamples; ++i) {
            const int32_t predicted = (k.c1 * p1 + k.c2 * p2) >> 12;
            const double ideal = static_cast<double>(x[i] - predicted) / scale;
            int32_t q = std::clamp(static_cast<int32_t>(std::lround(ideal)), -8, 7);
            // The clamp of the decoder can make the neighbour better; take the nearer decoded value.
            int32_t decoded = Clamp16(static_cast<int64_t>(q) * scale + predicted);
            for (int32_t other : {q - 1, q + 1}) {
                if (other < -8 || other > 7) continue;
                const int32_t alt = Clamp16(static_cast<int64_t>(other) * scale + predicted);
                if (std::abs(alt - x[i]) < std::abs(decoded - x[i])) {
                    q = other;
                    decoded = alt;
                }
            }
            const int64_t e = static_cast<int64_t>(decoded) - x[i];
            error += e * e;
            nibbles[i] = static_cast<uint8_t>(q & 0xF);
            p2 = p1;
            p1 = decoded;
        }
        if (error < bestError) {
            bestError = error;
            bestScale = scale;
            std::memcpy(bestNibbles, nibbles, sizeof nibbles);
            bestH1 = p1;
            bestH2 = p2;
        }
    }
    const uint16_t stored = static_cast<uint16_t>(bestScale - 1);
    out[0] = static_cast<uint8_t>(stored >> 8);
    out[1] = static_cast<uint8_t>(stored);
    for (uint32_t i = 0; i < kAdxFrameSamples / 2; ++i) {
        out[2 + i] = static_cast<uint8_t>((bestNibbles[2 * i] << 4) | bestNibbles[2 * i + 1]);
    }
    h1 = bestH1;
    h2 = bestH2;
}

}  // namespace

std::vector<uint8_t> EncodeAdx(const Pcm& pcm, const AdxLoop& loop, AdxInfo* info) {
    const uint16_t channels = pcm.channels == 0 ? 1 : pcm.channels;
    const size_t frames = pcm.Frames();
    const size_t blocks = (frames + kAdxFrameSamples - 1) / kAdxFrameSamples;
    const uint32_t blockBytes = kAdxFrameBytes * channels;

    AdxInfo result;
    result.samples = static_cast<uint32_t>(frames);
    result.channels = channels;
    const bool looping = loop.on && frames > 0;
    if (looping) {
        result.loopStart = static_cast<uint32_t>(std::min<uint64_t>(loop.start, frames - 1) / kAdxFrameSamples *
                                                 kAdxFrameSamples);
        result.loopEnd = static_cast<uint32_t>(loop.end == 0 ? frames : std::min<uint64_t>(loop.end, frames));
        if (result.loopEnd <= result.loopStart) result.loopEnd = static_cast<uint32_t>(frames);
        // The data offset puts the loop start's frame on a sector, as the disc's looping tracks do.
        const uint32_t startBytes = result.loopStart / kAdxFrameSamples * blockBytes;
        uint32_t offset = 0x40;
        offset += (0x800u - ((offset + startBytes) % 0x800u)) % 0x800u;
        result.dataOffset = offset;
        result.loopStartByte = offset + startBytes;
        result.loopEndByte = offset + static_cast<uint32_t>((result.loopEnd + kAdxFrameSamples - 1) / kAdxFrameSamples) *
                                          blockBytes;
    } else {
        result.dataOffset = 0x28;  // the disc's entries that do not loop: copyright offset 0x24
    }

    std::vector<uint8_t> out(result.dataOffset, 0);
    SetBe16(out, 0x00, 0x8000);
    SetBe16(out, 0x02, static_cast<uint16_t>(result.dataOffset - 4));
    out[0x04] = 3;     // encoding: fixed-coefficient ADX
    out[0x05] = 0x12;  // block size
    out[0x06] = 4;     // bits per sample
    out[0x07] = static_cast<uint8_t>(channels);
    SetBe32(out, 0x08, pcm.rate);
    SetBe32(out, 0x0C, result.samples);
    SetBe16(out, 0x10, kAdxCutoff);
    out[0x12] = 4;  // version 4, as on the disc
    out[0x13] = 0;  // flags: no key
    // +0x14 u32 0, +0x18..+0x1F the start history (silence).
    if (looping) {
        SetBe16(out, 0x22, 1);  // loop count
        SetBe32(out, 0x24, 1);  // loop type
        SetBe32(out, 0x28, result.loopStart);
        SetBe32(out, 0x2C, result.loopStartByte);
        SetBe32(out, 0x30, result.loopEnd);
        SetBe32(out, 0x34, result.loopEndByte);
    }
    std::memcpy(out.data() + result.dataOffset - 6, "(c)CRI", 6);

    const AdxCoefficients k = Coefficients(kAdxCutoff, pcm.rate);
    std::vector<int32_t> h1(channels, 0), h2(channels, 0);
    out.reserve(out.size() + blocks * blockBytes + 0x800);
    for (size_t b = 0; b < blocks; ++b) {
        const size_t first = b * kAdxFrameSamples;
        const size_t count = std::min<size_t>(kAdxFrameSamples, frames - first);
        for (uint16_t c = 0; c < channels; ++c) {
            uint8_t frame[kAdxFrameBytes];
            EncodeFrame(pcm.samples.data() + first * channels + c, channels, count, k, h1[c], h2[c], frame);
            out.insert(out.end(), frame, frame + kAdxFrameBytes);
        }
    }
    if (looping) {
        out.resize((out.size() + 0x7FFu) & ~size_t{0x7FF}, 0);
    } else {
        static const uint8_t kEnd[kAdxFrameBytes] = {0x80, 0x01, 0x00, 0x0E};
        out.insert(out.end(), kEnd, kEnd + kAdxFrameBytes);
    }
    if (info) *info = result;
    return out;
}

}  // namespace mods::sound
