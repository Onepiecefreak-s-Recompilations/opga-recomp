// The sound service (runtime/src/mods/adx_encoder.cpp, sound_service.cpp; docs/mod-system-phase3.md step 10) and the
// MusyX deferred pop fix (runtime/src/hle/opga/sound_pop.h):
//   - WAV parse and its refusals; the resampler (a sine keeps its frequency and level); the remix and the gain;
//   - ADX: the coefficients as ADX_GetCoefficient 802A1CB8 computes them; the header fields the game checks; the encoded
//     frames decoded with this test's own decoder, written from ADX_DecodeMono4 802A8528 / ADX_DecodeSte4AsSte 802A7FD8
//     (scale = (word & 0x1FFF) + 1, high nibble first, (c1 * h1 + c2 * h2) >> 12, clamped history); the SNR against the
//     source, with the threshold set from a disc entry decoded and encoded again (OPGA_TEST_DISC_FILES; without the disc
//     a fixed 20 dB); the loop block and its sector;
//   - cues: content/sounds/*.toml rows and their refusals, the registry (ids, vanilla names, Find, MusicStream), the
//     encode cache and its stamp, the AFS append (mods/afs_writer.h AfsExtraFile) and the stream ids, Play through a fake
//     player, the report rows;
//   - the pop fix on a fake guest: PushGroup and PopGroup ported from 80231734 / 80231520 with the drain's
//     ClearFxBase(caller's word), then push A, push B, pop A (deferred), pop B (drains A): A's FX base is 0xFFFF with the
//     fix and kept without; a deeper out-of-order release; the append-path drain that cleared the caller's base.
#include "hle/opga/sound_pop.h"
#include "mods/adx_encoder.h"
#include "mods/afs_writer.h"
#include "mods/composed_file.h"
#include "mods/sound_service.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace mods;
using namespace mods::sound;

namespace {

int g_failures = 0;
fs::path g_base;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

fs::path NewRoot(const std::string& name) {
    const fs::path root = g_base / name;
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    return root;
}

void WriteFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}
void WriteText(const fs::path& path, const std::string& text) {
    WriteFile(path, std::vector<uint8_t>(text.begin(), text.end()));
}
std::vector<uint8_t> ReadFile(const fs::path& path, uint64_t offset = 0, uint64_t length = UINT64_MAX) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || offset >= size) return {};
    const uint64_t take = std::min<uint64_t>(size - offset, length);
    std::vector<uint8_t> out(static_cast<size_t>(take));
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(take));
    return out;
}

uint16_t Be16(const std::vector<uint8_t>& b, size_t at) { return static_cast<uint16_t>((b[at] << 8) | b[at + 1]); }
uint32_t Be32(const std::vector<uint8_t>& b, size_t at) {
    return (uint32_t{b[at]} << 24) | (uint32_t{b[at + 1]} << 16) | (uint32_t{b[at + 2]} << 8) | b[at + 3];
}

bool HasLine(const std::vector<ReportLine>& report, ReportLine::Level level, const std::string& text) {
    for (const ReportLine& line : report) {
        if (line.level == level && line.text.find(text) != std::string::npos) return true;
    }
    return false;
}

// ------------------------------------------------------------------------ the test's own ADX decoder (the game's)

struct Decoded {
    uint32_t rate = 0;
    uint16_t channels = 0;
    std::vector<int16_t> samples;  // interleaved, the header's sample count
    bool ok = false;
};

// ADX_DecodeInfo 802A1B4C / ADX_GetCoefficient 802A1CB8 / ADX_DecodeMono4 802A8528 / ADX_DecodeSte4AsSte 802A7FD8,
// written from the Ghidra notes, independent of the encoder (the coefficients are recomputed here).
Decoded DecodeAdx(const std::vector<uint8_t>& adx) {
    Decoded out;
    if (adx.size() < 0x14 || Be16(adx, 0) != 0x8000) return out;
    const uint32_t data = Be16(adx, 2) + 4u;
    if (adx[4] != 3 || adx[5] != 0x12 || adx[6] != 4) return out;
    out.channels = adx[7];
    out.rate = Be32(adx, 8);
    const uint32_t total = Be32(adx, 0xC);
    const uint16_t cutoff = Be16(adx, 0x10);
    const float x = (6.2831855f * static_cast<float>(cutoff)) / static_cast<float>(out.rate);
    const float a = static_cast<float>(std::sqrt(2.0)) - static_cast<float>(std::cos(static_cast<double>(x)));
    const float b = static_cast<float>(std::sqrt(2.0)) - 1.0f;
    const float c = (a - static_cast<float>(std::sqrt(static_cast<double>((a + b) * (a - b))))) / b;
    const int32_t c1 = static_cast<int32_t>(4096.0f * (2.0f * c));
    const int32_t c2 = static_cast<int32_t>(4096.0f * ((-c) * c));
    int32_t h[2][2] = {{0, 0}, {0, 0}};
    if (adx[0x12] >= 4 && data >= 0x20) {  // ExHist: version 4 history words +0x18..+0x1E
        h[0][0] = static_cast<int16_t>(Be16(adx, 0x18));
        h[0][1] = static_cast<int16_t>(Be16(adx, 0x1A));
        h[1][0] = static_cast<int16_t>(Be16(adx, 0x1C));
        h[1][1] = static_cast<int16_t>(Be16(adx, 0x1E));
    }
    out.samples.assign(static_cast<size_t>(total) * out.channels, 0);
    size_t at = data;
    for (uint32_t frame = 0; frame * 32 < total; ++frame) {
        for (uint16_t ch = 0; ch < out.channels; ++ch, at += 18) {
            if (at + 18 > adx.size()) return out;
            const uint16_t raw = Be16(adx, at);
            if (raw & 0x8000) return out;  // the end frame: stop
            const int32_t scale = (raw & 0x1FFF) + 1;
            for (int i = 0; i < 32; ++i) {
                const uint8_t byte = adx[at + 2 + i / 2];
                int32_t nibble = (i & 1) ? (byte & 0xF) : (byte >> 4);
                if (nibble >= 8) nibble -= 16;
                int32_t s = nibble * scale + ((c1 * h[ch][0] + c2 * h[ch][1]) >> 12);
                s = std::clamp(s, -32768, 32767);
                h[ch][1] = h[ch][0];
                h[ch][0] = s;
                const size_t n = static_cast<size_t>(frame) * 32 + i;
                if (n < total) out.samples[n * out.channels + ch] = static_cast<int16_t>(s);
            }
        }
    }
    out.ok = true;
    return out;
}

double SnrDb(const std::vector<int16_t>& reference, const std::vector<int16_t>& test) {
    double signal = 0.0, noise = 0.0;
    const size_t n = std::min(reference.size(), test.size());
    for (size_t i = 0; i < n; ++i) {
        signal += static_cast<double>(reference[i]) * reference[i];
        const double d = static_cast<double>(reference[i]) - test[i];
        noise += d * d;
    }
    if (noise == 0.0) return 200.0;
    return 10.0 * std::log10(signal / noise);
}

Pcm Tone(uint32_t rate, uint16_t channels, double seconds, double hz, double level, double hz2 = 0.0) {
    Pcm pcm;
    pcm.rate = rate;
    pcm.channels = channels;
    const size_t frames = static_cast<size_t>(seconds * rate);
    pcm.samples.resize(frames * channels);
    for (size_t f = 0; f < frames; ++f) {
        const double t = static_cast<double>(f) / rate;
        for (uint16_t c = 0; c < channels; ++c) {
            double v = std::sin(2.0 * 3.14159265358979 * hz * t + c * 0.7);
            if (hz2 != 0.0) v = 0.6 * v + 0.4 * std::sin(2.0 * 3.14159265358979 * hz2 * t);
            pcm.samples[f * channels + c] = static_cast<int16_t>(std::lround(v * level));
        }
    }
    return pcm;
}

// ------------------------------------------------------------------------------------------------------------ WAV

void WavParse() {
    const Pcm tone = Tone(22050, 2, 0.1, 440.0, 8000.0);
    const std::vector<uint8_t> wav = WriteWav(tone);
    std::string error;
    const std::optional<Pcm> back = ReadWav(wav.data(), wav.size(), &error);
    Check(back && back->rate == 22050 && back->channels == 2 && back->samples == tone.samples, "wav: round trip");

    // A LIST chunk before fmt, an odd-sized chunk with its pad byte.
    std::vector<uint8_t> extra(wav.begin(), wav.begin() + 12);
    const uint8_t list[] = {'L', 'I', 'S', 'T', 3, 0, 0, 0, 'a', 'b', 'c', 0};
    extra.insert(extra.end(), list, list + sizeof list);
    extra.insert(extra.end(), wav.begin() + 12, wav.end());
    const std::optional<Pcm> skipped = ReadWav(extra.data(), extra.size(), &error);
    Check(skipped && skipped->samples == tone.samples, "wav: an odd chunk before fmt is skipped");

    std::vector<uint8_t> eight = wav;
    eight[34] = 8;  // bits
    Check(!ReadWav(eight.data(), eight.size(), &error) && error.find("only 16-bit PCM") != std::string::npos,
          "wav: 8 bits refused: " + error);
    std::vector<uint8_t> three = wav;
    three[22] = 3;
    three[32] = 6;
    Check(!ReadWav(three.data(), three.size(), &error) && error.find("3 channels") != std::string::npos,
          "wav: 3 channels refused: " + error);
    std::vector<uint8_t> floats = wav;
    floats[20] = 3;  // IEEE float
    Check(!ReadWav(floats.data(), floats.size(), &error) && error.find("format 3") != std::string::npos,
          "wav: float refused: " + error);
    const std::vector<uint8_t> noData(wav.begin(), wav.begin() + 36);
    Check(!ReadWav(noData.data(), noData.size(), &error) && error == "no data chunk", "wav: no data: " + error);
    const uint8_t junk[] = {'R', 'I', 'F', 'X', 0, 0, 0, 0, 'W', 'A', 'V', 'E'};
    Check(!ReadWav(junk, sizeof junk, &error) && error == "not a RIFF WAVE file", "wav: not RIFF");
}

// ------------------------------------------------------------------------------------------------------ resample

// The tone's level and phase fit at `hz` (least squares), and the residual.
void Fit(const Pcm& pcm, double hz, double& amplitude, double& residualDb) {
    double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0, yy = 0;
    const size_t skip = 200;  // the kernel's edges
    for (size_t i = skip; i + skip < pcm.Frames(); ++i) {
        const double t = static_cast<double>(i) / pcm.rate;
        const double s = std::sin(2.0 * 3.14159265358979 * hz * t), c = std::cos(2.0 * 3.14159265358979 * hz * t);
        const double y = pcm.samples[i * pcm.channels];
        ss += s * s;
        sc += s * c;
        cc += c * c;
        ys += y * s;
        yc += y * c;
        yy += y * y;
    }
    const double det = ss * cc - sc * sc;
    const double a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    amplitude = std::sqrt(a * a + b * b);
    const double fitted = a * ys + b * yc;  // energy of the fit
    residualDb = 10.0 * std::log10(fitted / std::max(1e-9, yy - fitted));
}

void Resampler() {
    const Pcm in = Tone(44100, 1, 1.0, 1000.0, 10000.0);
    const Pcm out = Resample(in, 48000);
    Check(out.rate == 48000 && out.channels == 1, "resample: rate and channels");
    Check(std::llabs(static_cast<long long>(out.Frames()) - 48000) <= 1, "resample: 1 s stays 1 s (" + std::to_string(out.Frames()) + ")");
    double amplitude = 0, residual = 0;
    Fit(out, 1000.0, amplitude, residual);
    Check(std::fabs(amplitude - 10000.0) < 100.0, "resample 44.1k->48k: level kept (" + std::to_string(amplitude) + ")");
    Check(residual > 50.0, "resample 44.1k->48k: a clean 1 kHz (" + std::to_string(residual) + " dB)");

    // Down: 96 kHz with a 30 kHz tone (above the new Nyquist) is filtered away, the 1 kHz tone kept.
    Pcm high = Tone(96000, 1, 0.5, 1000.0, 8000.0);
    const Pcm alias = Tone(96000, 1, 0.5, 30000.0, 8000.0);
    for (size_t i = 0; i < high.samples.size(); ++i) high.samples[i] = static_cast<int16_t>(high.samples[i] + alias.samples[i] / 2);
    const Pcm down = Resample(high, 48000);
    Fit(down, 1000.0, amplitude, residual);
    Check(std::fabs(amplitude - 8000.0) < 120.0 && residual > 35.0,
          "resample 96k->48k: the 30 kHz tone is removed (" + std::to_string(amplitude) + ", " + std::to_string(residual) +
              " dB)");
    const Pcm same = Resample(out, 48000);
    Check(same.samples == out.samples, "resample: the same rate is the input");

    const Pcm stereo = Remix(in, 2);
    Check(stereo.channels == 2 && stereo.samples[200] == in.samples[100] && stereo.samples[201] == in.samples[100],
          "remix: mono to stereo");
    Pcm lr;
    lr.rate = 48000;
    lr.channels = 2;
    lr.samples = {100, 300, -5, -6, 32767, 32767};
    const Pcm mono = Remix(lr, 1);
    Check(mono.samples == std::vector<int16_t>({200, -5, 32767}), "remix: stereo to mono is the mean");
    Pcm loud = lr;
    ApplyGain(loud, 2.0);
    Check(loud.samples == std::vector<int16_t>({200, 600, -10, -12, 32767, 32767}), "gain: doubled and clamped");
}

// ---------------------------------------------------------------------------------------------------------- ADX

void Coefficient() {
    const AdxCoefficients k48 = Coefficients(500, 48000);
    Check(k48.c1 == 7400 && k48.c2 == -3342, "coefficients 500 Hz at 48000: 7400, -3342 (" + std::to_string(k48.c1) +
                                                 ", " + std::to_string(k48.c2) + ")");
    const AdxCoefficients k44 = Coefficients(500, 44100);
    Check(k44.c1 == 7334 && k44.c2 == -3283, "coefficients at 44100: 7334, -3283");
    const AdxCoefficients k32 = Coefficients(500, 32000);
    Check(k32.c1 == 7034 && k32.c2 == -3020, "coefficients at 32000: 7034, -3020");
    const AdxCoefficients k24 = Coefficients(500, 24000);
    Check(k24.c1 == 6687 && k24.c2 == -2729, "coefficients at 24000: 6687, -2729");
}

// Without the disc: 30 dB (the disc entry gives about 43 dB through the encoder, so the threshold is then about 37 dB).
double g_threshold = 30.0;

// The disc's oga_bgm.afs entry 0 (mono, 71,582 samples): decoded, encoded again, decoded: the SNR of a vanilla sound
// through the encoder sets the threshold for the synthetic ones.
void VanillaThreshold() {
    fs::path files;
    if (const char* env = std::getenv("OPGA_TEST_DISC_FILES")) files = env;
#ifdef OPGA_TEST_DISC_FILES
    else files = OPGA_TEST_DISC_FILES;
#endif
    const fs::path bgm = files / "oga_bgm.afs";
    std::error_code ec;
    if (files.empty() || !fs::is_regular_file(bgm, ec)) {
        std::printf("sound service: no extracted disc at %s; the vanilla threshold is the fixed %.0f dB\n",
                    files.string().c_str(), g_threshold);
        return;
    }
    const std::optional<afs::Archive> archive = afs::ReadArchive(bgm);
    Check(archive && archive->count == 878, "disc: oga_bgm.afs has 878 entries");
    if (!archive) return;
    for (const uint32_t index : {0u, 189u}) {
        const afs::Entry entry = archive->entries[index];
        // Entry 189 (bgm_title, 98 s stereo) is long: its first 0x40000 bytes, with the sample count cut to them.
        std::vector<uint8_t> adx = ReadFile(bgm, entry.offset, std::min<uint32_t>(entry.size, 0x40000));
        const uint32_t data = Be16(adx, 2) + 4u;
        Check(Be16(adx, 0) == 0x8000 && adx[0x12] == 4 && adx[0x13] == 0 && Be16(adx, 0x10) == 500,
              "disc entry " + std::to_string(index) + ": version 4, no key, cutoff 500");
        const uint32_t frames = static_cast<uint32_t>((adx.size() - data) / (18u * adx[7]));
        const uint32_t total = std::min(Be32(adx, 0xC), frames * 32u);
        adx[0xC] = static_cast<uint8_t>(total >> 24);
        adx[0xD] = static_cast<uint8_t>(total >> 16);
        adx[0xE] = static_cast<uint8_t>(total >> 8);
        adx[0xF] = static_cast<uint8_t>(total);
        const Decoded vanilla = DecodeAdx(adx);
        Check(vanilla.ok && vanilla.samples.size() == size_t{total} * vanilla.channels,
              "disc entry " + std::to_string(index) + " decodes");
        if (!vanilla.ok) continue;
        int16_t peak = 0;
        for (int16_t s : vanilla.samples) peak = std::max<int16_t>(peak, static_cast<int16_t>(std::abs(s)));
        Check(peak > 1000, "disc entry " + std::to_string(index) + ": not silence");
        Pcm pcm;
        pcm.rate = vanilla.rate;
        pcm.channels = vanilla.channels;
        pcm.samples = vanilla.samples;
        const Decoded again = DecodeAdx(EncodeAdx(pcm));
        const double snr = SnrDb(vanilla.samples, again.samples);
        std::printf("sound service: disc entry %u (%u ch) decoded and encoded again: SNR %.1f dB\n", index,
                    vanilla.channels, snr);
        Check(snr > 15.0, "disc entry " + std::to_string(index) + ": the re-encode is close (" + std::to_string(snr) + " dB)");
        if (index == 0) g_threshold = snr - 6.0;
    }
    std::printf("sound service: SNR threshold %.1f dB\n", g_threshold);
}

void AdxEncode() {
    // Mono, not looping: the disc's shape.
    const Pcm mono = Tone(48000, 1, 0.75, 523.25, 12000.0, 3100.0);
    AdxInfo info;
    const std::vector<uint8_t> adx = EncodeAdx(mono, {}, &info);
    Check(Be16(adx, 0) == 0x8000 && Be16(adx, 2) == 0x24, "adx: signature, copyright offset 0x24");
    Check(adx[4] == 3 && adx[5] == 0x12 && adx[6] == 4 && adx[7] == 1, "adx: encoding 3, block 0x12, 4 bits, 1 channel");
    Check(Be32(adx, 8) == 48000 && Be32(adx, 0xC) == 36000, "adx: rate and sample count");
    Check(Be16(adx, 0x10) == 500 && adx[0x12] == 4 && adx[0x13] == 0, "adx: cutoff 500, version 4, flags 0");
    Check(std::memcmp(adx.data() + 0x22, "(c)CRI", 6) == 0 && info.dataOffset == 0x28, "adx: (c)CRI before the data");
    const size_t frames = (36000 + 31) / 32;
    Check(adx.size() == 0x28 + frames * 18 + 18, "adx: data, then one end frame (" + std::to_string(adx.size()) + ")");
    Check(adx[adx.size() - 18] == 0x80 && adx[adx.size() - 17] == 0x01 && adx[adx.size() - 16] == 0x00 &&
              adx[adx.size() - 15] == 0x0E,
          "adx: the end frame 0x8001 0x000E");
    bool scalesOk = true;
    for (size_t f = 0; f < frames; ++f) scalesOk = scalesOk && (Be16(adx, 0x28 + f * 18) & 0xE000) == 0;
    Check(scalesOk, "adx: every scale word fits 13 bits");
    const Decoded back = DecodeAdx(adx);
    Check(back.ok && back.channels == 1 && back.samples.size() == 36000, "adx: decodes");
    const double snr = SnrDb(mono.samples, back.samples);
    std::printf("sound service: mono tone SNR %.1f dB\n", snr);
    Check(snr > g_threshold, "adx mono: SNR " + std::to_string(snr) + " dB above " + std::to_string(g_threshold));

    // Stereo, looping: the loop block at +0x20 and the loop start's frame on a sector.
    const Pcm stereo = Tone(48000, 2, 2.0, 220.0, 9000.0, 1760.0);
    AdxLoop loop;
    loop.on = true;
    loop.start = 24010;  // rounded down to 24000
    const std::vector<uint8_t> looped = EncodeAdx(stereo, loop, &info);
    Check(adx.size() > 0 && Be16(looped, 2) + 4u == info.dataOffset && info.dataOffset >= 0x40,
          "adx loop: the data offset leaves room for the loop block");
    Check(Be16(looped, 0x22) == 1 && Be32(looped, 0x24) == 1, "adx loop: loop count 1, type 1");
    Check(Be32(looped, 0x28) == 24000 && Be32(looped, 0x30) == 96000, "adx loop: start 24000, end 96000");
    Check(Be32(looped, 0x2C) == info.dataOffset + 24000 / 32 * 36 && Be32(looped, 0x2C) % 0x800 == 0,
          "adx loop: the loop start byte is a frame start on a sector");
    Check(Be32(looped, 0x34) == info.dataOffset + 3000 * 36, "adx loop: the loop end byte");
    Check(looped.size() % 0x800 == 0 && std::memcmp(looped.data() + info.dataOffset - 6, "(c)CRI", 6) == 0,
          "adx loop: padded to a sector, (c)CRI before the data");
    const Decoded back2 = DecodeAdx(looped);
    const double snr2 = SnrDb(stereo.samples, back2.samples);
    std::printf("sound service: stereo tone SNR %.1f dB\n", snr2);
    Check(back2.ok && back2.channels == 2 && snr2 > g_threshold, "adx stereo: SNR " + std::to_string(snr2));

    // A loud square wave (clipping in the predictor) and silence.
    Pcm square;
    square.rate = 48000;
    square.channels = 1;
    for (int i = 0; i < 9600; ++i) square.samples.push_back((i / 60) % 2 ? 32767 : -32768);
    const double snr3 = SnrDb(square.samples, DecodeAdx(EncodeAdx(square)).samples);
    Check(snr3 > 10.0, "adx: a full-scale square survives (" + std::to_string(snr3) + " dB)");
    Pcm silence;
    silence.rate = 48000;
    silence.channels = 1;
    silence.samples.assign(1000, 0);
    const Decoded quiet = DecodeAdx(EncodeAdx(silence));
    Check(quiet.ok && std::all_of(quiet.samples.begin(), quiet.samples.end(), [](int16_t s) { return s == 0; }),
          "adx: silence stays silence");
}

// ---------------------------------------------------------------------------------------------------------- cues

void MakeAfs(const fs::path& path, const std::vector<std::vector<uint8_t>>& entries, const std::vector<std::string>& names) {
    std::vector<uint32_t> sizes;
    for (const auto& e : entries) sizes.push_back(static_cast<uint32_t>(e.size()));
    const afs::Layout layout = afs::Place(sizes, 0x800, static_cast<uint32_t>(entries.size() * afs::kNameRecord));
    std::vector<uint8_t> bytes = afs::WriteHeader(layout, sizes);
    bytes.resize(static_cast<size_t>(layout.size), 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        std::memcpy(bytes.data() + layout.offsets[i], entries[i].data(), entries[i].size());
        const std::vector<uint8_t> record = afs::NameRecord(names[i]);
        std::memcpy(bytes.data() + layout.nameTableOffset + i * afs::kNameRecord, record.data(), record.size());
    }
    WriteFile(path, bytes);
}

std::optional<uint32_t> VanillaBgm(std::string_view name) {
    if (name == "bgm_tours") return 0x80BF;
    if (name == "bgm_title") return 0x80BD;
    return std::nullopt;
}

void Cues() {
    const fs::path root = NewRoot("cues");
    const fs::path mod = root / "sound-mod";
    WriteFile(mod / "content/sounds/chime.wav", WriteWav(Tone(22050, 1, 0.5, 880.0, 9000.0)));
    WriteFile(mod / "content/sounds/theme.wav", WriteWav(Tone(32000, 2, 1.0, 330.0, 7000.0)));
    WriteText(mod / "content/sounds/a.toml",
              "[[cue]]\nid = \"chime\"\nkind = \"effect\"\nfile = \"chime.wav\"\nvolume = 0.5\n\n"
              "[[cue]]\nid = \"theme\"\nkind = \"music\"\nfile = \"theme.wav\"\nloop = true\nloop_start = 0.25\n\n"
              "[[cue]]\nid = \"tours\"\nkind = \"music\"\nstream = \"vanilla:bgm_tours\"\n\n"
              "[[cue]]\nid = \"hit\"\nkind = \"effect\"\ngame_sound = 0x3D\nvolume = 2.0\n\n"
              "[[cue]]\nid = \"Bad Id\"\nkind = \"effect\"\nfile = \"chime.wav\"\n\n"
              "[[cue]]\nid = \"two\"\nkind = \"effect\"\nfile = \"chime.wav\"\ngame_sound = 1\n\n"
              "[[cue]]\nid = \"gone\"\nkind = \"voice\"\nfile = \"missing.wav\"\n\n"
              "[[cue]]\nid = \"escape\"\nkind = \"voice\"\nfile = \"../x.wav\"\n\n"
              "[[cue]]\nid = \"song\"\nkind = \"music\"\ngame_sound = 1\n\n"
              "[[cue]]\nid = \"far\"\nkind = \"music\"\nstream = 0xC000\n\n"
              "[[cue]]\nid = \"nope\"\nkind = \"music\"\nstream = \"vanilla:bgm_nothing\"\n\n"
              "[[cue]]\nid = \"what\"\nkind = \"jingle\"\nfile = \"chime.wav\"\n");
    WriteText(mod / "content/sounds/b.toml", "[[cue]]\nid = \"chime\"\nkind = \"voice\"\nstream = 0xA001\nextra = 1\n");
    WriteText(mod / "content/sounds/c.toml", "[[cue]\nid = \n");
    std::vector<ReportLine> report;
    std::vector<Cue> cues = CollectCues(mod, "sound-mod", report);
    Check(HasLine(report, ReportLine::Level::Error, "a cue needs id"), "cue: a bad id");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'two': exactly one of file, stream and game_sound"), "cue: two sources");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'gone': missing.wav does not exist"), "cue: a missing file");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'escape': file may not leave content/sounds/"), "cue: ..");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'song': a game sound cannot be music"), "cue: game sound music");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'far': stream 49152 is not a disc stream id"), "cue: stream range");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'what': kind 'jingle'"), "cue: a bad kind");
    Check(HasLine(report, ReportLine::Level::Warning, "cue 'hit': volume applies to file cues only"), "cue: volume of a game sound");
    Check(HasLine(report, ReportLine::Level::Warning, "b.toml:5: unknown key 'extra'"), "cue: an unknown key");
    Check(HasLine(report, ReportLine::Level::Error, "c.toml:1: not valid TOML"), "cue: bad TOML");
    Check(cues.size() == 6, "cues: chime, theme, tours, hit, nope, b's chime (" + std::to_string(cues.size()) + ")");

    Registry registry;
    registry.SetVanillaNames(&VanillaBgm);
    registry.Load(cues, report);
    Check(HasLine(report, ReportLine::Level::Error, "b.toml: cue 'chime' is defined again"), "registry: a repeated id");
    Check(HasLine(report, ReportLine::Level::Error, "cue 'nope': stream 'vanilla:bgm_nothing'"), "registry: an unknown name");
    Check(registry.All().size() == 4, "registry: four cues (" + std::to_string(registry.All().size()) + ")");

    // Without a set folder file cues are dropped.
    {
        Registry noCache;
        noCache.SetVanillaNames(&VanillaBgm);
        noCache.Load(cues, report);
        std::vector<ReportLine> lines;
        noCache.Prepare({}, lines);
        Check(HasLine(lines, ReportLine::Level::Warning, "no set cache folder") && noCache.All().size() == 2,
              "prepare: no cache folder drops the file cues");
    }

    const fs::path set = root / "Cache/mods/0123456789abcdef";
    report.clear();
    registry.Prepare(set, report);
    Check(report.empty(), "prepare: no report lines");
    const Cue* chime = registry.Find("sound-mod", "chime", nullptr);
    const Cue* theme = registry.Find("other", "sound-mod:theme", nullptr);
    Check(chime && chime->archive == "eventeng.afs" && chime->entryName == "chime.adx" && !chime->cached &&
              chime->samples == 24000,
          "prepare: chime encoded for eventeng.afs, 0.5 s at 48 kHz");
    Check(theme && theme->archive == "oga_bgm.afs" && theme->loop && theme->samples == 48000, "prepare: theme for oga_bgm.afs");
    const std::vector<uint8_t> chimeAdx = ReadFile(set / "sounds/sound-mod/chime.adx");
    Check(chimeAdx.size() == chime->adxBytes && chimeAdx[7] == 1 && Be32(chimeAdx, 8) == 48000, "prepare: the chime ADX file");
    const std::vector<uint8_t> themeAdx = ReadFile(set / "sounds/sound-mod/theme.adx");
    Check(themeAdx.size() > 0x40 && themeAdx[7] == 2 && Be32(themeAdx, 0x28) == 12000 && Be16(themeAdx, 0x22) == 1,
          "prepare: theme is stereo and loops from 0.25 s");
    // The volume: chime at 0.5 of a 9000 tone.
    const Decoded chimeBack = DecodeAdx(chimeAdx);
    int peak = 0;
    for (int16_t s : chimeBack.samples) peak = std::max(peak, std::abs(static_cast<int>(s)));
    Check(peak > 4000 && peak < 5000, "prepare: volume 0.5 halves the level (" + std::to_string(peak) + ")");
    Check(fs::exists(set / "sounds/sound-mod/chime.stamp"), "prepare: a stamp");

    // Again: reused from the cache.
    Registry again;
    again.Load(cues, report);
    again.Prepare(set, report);
    const Cue* cached = again.Find("sound-mod", "chime", nullptr);
    Check(cached && cached->cached && cached->samples == 24000 && cached->adxBytes == chime->adxBytes,
          "prepare: the second start reuses the ADX");

    // Lookup.
    std::string why;
    Check(registry.Find("sound-mod", "nothing", &why) == nullptr && why.find("has no cue 'nothing'") != std::string::npos,
          "find: an unknown own cue: " + why);
    Check(registry.Find("x", "other:chime", &why) == nullptr && why == "no cue 'other:chime'", "find: another mod's");
    const Cue* tours = registry.Find("anyone", "vanilla:bgm_tours", &why);
    Check(tours && tours->stream == 0x80BF && tours->kind == Kind::Music, "find: vanilla:bgm_tours");
    Check(registry.Find("anyone", "vanilla:bgm_tours", nullptr) == tours, "find: the vanilla cue is kept");
    Check(registry.Find("anyone", "vanilla:nothing", &why) == nullptr, "find: an unknown vanilla name");
    Check(registry.MusicStream("sound-mod", "tours", &why) == 0x80BFu, "music stream: a stream cue");
    Check(!registry.MusicStream("sound-mod", "chime", &why) && why.find("not music") != std::string::npos,
          "music stream: an effect is refused: " + why);
    Check(!registry.MusicStream("sound-mod", "theme", &why) && why.find("not composed") != std::string::npos,
          "music stream: before the composition: " + why);

    // The AFS append: the base archives and the composer's extra files.
    const fs::path bgm = root / "oga_bgm.afs";
    MakeAfs(bgm, {std::vector<uint8_t>(0x900, 1), std::vector<uint8_t>(0x100, 2)}, {"a.adx", "b.adx"});
    Check(registry.Archives() == std::vector<std::string>({"eventeng.afs", "oga_bgm.afs"}), "archives");
    AfsComposeInput input;
    input.name = "oga_bgm.afs";
    input.base = bgm;
    input.sources.push_back({"sound-mod", root / "none", registry.AfsFiles("oga_bgm.afs", "sound-mod")});
    Check(input.sources[0].extra.size() == 1 && input.sources[0].extra[0].name == "theme.adx", "afs files: theme");
    const AfsComposeResult composed = ComposeAfs(input);
    Check(composed.file && composed.appended == 1 && composed.entries.size() == 1 && composed.entries[0].index == 2 &&
              composed.entries[0].streamId == 0x8002 && composed.entries[0].path == "theme.adx",
          "compose: theme appended as entry 2, stream 0x8002");
    if (composed.file) {
        const std::optional<afs::Archive> header = [&]() -> std::optional<afs::Archive> {
            std::vector<uint8_t> head(0x800);
            ComposedReadError error;
            if (!composed.file->Read(0, 0x800, head.data(), error)) return std::nullopt;
            return afs::ParseHeader(head.data(), head.size());
        }();
        Check(header && header->count == 3 && header->entries[2].size == themeAdx.size(), "compose: the header has the ADX");
        if (header && header->count == 3) {
            std::vector<uint8_t> body(themeAdx.size());
            ComposedReadError error;
            Check(composed.file->Read(header->entries[2].offset, static_cast<uint32_t>(body.size()), body.data(), error) &&
                      body == themeAdx,
                  "compose: entry 2 is the ADX");
        }
    }
    // A cue named like an index is still appended.
    {
        std::vector<AfsExtraFile> extra = {{"0001.adx", set / "sounds/sound-mod/chime.adx", "x"}};
        AfsComposeInput numbered = input;
        numbered.sources[0].extra = extra;
        const AfsComposeResult r = ComposeAfs(numbered);
        Check(r.appended == 1 && r.replaced == 0 && r.entries.size() == 1 && r.entries[0].index == 2,
              "compose: an extra file is never a replacement");
    }
    registry.Resolve(composed.entries);
    Check(registry.MusicStream("sound-mod", "theme", &why) == 0x8002u, "resolve: theme is stream 0x8002");
    Check(StreamKind(0x8002) == Kind::Music && !StreamKind(0x8001) && !StreamKind(0x80BF), "stream kind");
    const std::vector<ArchiveEntry> eventEntries = {{"eventeng.afs", "chime.adx", "sound-mod", "", 1409, 0xA581}};
    registry.Resolve(eventEntries);
    Check(chime->stream == 0xA581 && chime->index == 1409 && StreamKind(0xA581) == Kind::Effect, "resolve: chime 0xA581");

    // Rows.
    const std::vector<SoundRow> rows = registry.Rows();
    Check(rows.size() == 4 && rows[0].cue == "sound-mod:chime" && rows[0].archive == "eventeng.afs" &&
              rows[0].index == 1409 && rows[0].id == 0xA581 &&
              rows[0].source.find("content/sounds/a.toml: chime.wav (0.50 s,") == 0,
          "rows: chime (" + (rows.empty() ? std::string() : rows[0].source) + ")");
    Check(rows.size() == 4 && rows[2].source == "content/sounds/a.toml: stream 0x80BF" && rows[2].index == 191 &&
              rows[3].source == "content/sounds/a.toml: game sound 0x003D" && rows[3].archive.empty(),
          "rows: tours and hit");

    // Play through a fake player.
    std::vector<std::string> calls;
    uint32_t nextSlot = 0x81234000;
    Player player;
    player.lsStreamPlay = [&](uint32_t id, uint32_t channels, int32_t rate) {
        calls.push_back("ls " + std::to_string(id) + " " + std::to_string(channels) + " " + std::to_string(rate));
        return nextSlot;
    };
    player.soundPlay = [&](uint32_t id, uint32_t handle[3]) -> uint32_t {
        calls.push_back("sound " + std::to_string(id));
        handle[0] = id;
        handle[1] = nextSlot;
        handle[2] = 7;
        return nextSlot != 0 ? 1 : 0;
    };
    player.slotIndex = [](uint32_t slot) { return slot == 0x81234000 ? 3 : -1; };
    registry.SetPlayer(player);
    PlayResult r = registry.Play(*registry.Find("sound-mod", "theme", nullptr));
    Check(r.state == PlayResult::State::Playing && r.slotIndex == 3 && calls.back() == "ls 32770 2 -1",
          "play: music on LsStream::Play(id, 2, -1)");
    r = registry.Play(*chime);
    Check(r.state == PlayResult::State::Playing && calls.back() == "sound 42369" && r.slotIndex == 3,
          "play: an effect through Sound::Play");
    r = registry.Play(*registry.Find("sound-mod", "hit", nullptr));
    Check(r.state == PlayResult::State::Playing && calls.back() == "sound 61", "play: a game sound");
    nextSlot = 0;
    r = registry.Play(*registry.Find("sound-mod", "tours", nullptr));
    Check(r.state == PlayResult::State::Busy && r.why.find("80232FC0 returned 0") != std::string::npos, "play: busy");
    r = registry.Play(*chime);
    Check(r.state == PlayResult::State::Busy, "play: an effect busy");
    Registry unresolved;
    unresolved.Load(cues, report);
    unresolved.Prepare(set, report);
    r = unresolved.Play(*unresolved.Find("sound-mod", "chime", nullptr));
    Check(r.state == PlayResult::State::Failed && r.why.find("not composed") != std::string::npos,
          "play: a cue without a stream fails");
    registry.Clear();
    Check(!StreamKind(0x8002), "clear: the stream kinds go");
}

// ------------------------------------------------------------------------------------------- the pop fix, fake guest

struct FakeGuest {
    std::map<uint32_t, uint8_t> bytes;
    uint32_t Read32(uint32_t a) const {
        uint32_t v = 0;
        for (uint32_t i = 0; i < 4; ++i) {
            const auto f = bytes.find(a + i);
            v = (v << 8) | (f == bytes.end() ? 0u : f->second);
        }
        return v;
    }
    uint16_t Read16(uint32_t a) const { return static_cast<uint16_t>(Read32(a) >> 16); }
    void Write32(uint32_t a, uint32_t v) {
        for (uint32_t i = 0; i < 4; ++i) bytes[a + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
    }
    void Write16(uint32_t a, uint16_t v) {
        bytes[a] = static_cast<uint8_t>(v >> 8);
        bytes[a + 1] = static_cast<uint8_t>(v);
    }
    std::vector<uint32_t> freed;
    int musyxPops = 0;

    void Init() {
        using namespace opga_sound_pop;
        Write32(kStackTop, 0xFFFFFFFF);
        Write32(kDeferredLast, 0xFFFFFFFF);
        for (uint32_t g = 0; g < 512; ++g) Write16(kFxBase + 2 * g, 0xFFFF);
    }
    uint16_t Base(uint32_t word) const { return Read16(opga_sound_pop::FxBaseAddress(word)); }

    // SoundBank::PushGroup 80231734: SetFxBase, then the word on the stack.
    void Push(uint32_t word) {
        using namespace opga_sound_pop;
        Write16(FxBaseAddress(word), static_cast<uint16_t>(word & 0xFFFF));
        const int32_t top = static_cast<int32_t>(Read32(kStackTop)) + 1;
        Write32(kStackTop, static_cast<uint32_t>(top));
        Write32(kGroupStack + 4 * top, word);
    }

    // SoundBank::PopGroup 80231520 as the game has it (Ghidra opga, 2027-01-01), drain bug included.
    void Pop(uint32_t word, uint32_t block) {
        using namespace opga_sound_pop;
        int32_t top = static_cast<int32_t>(Read32(kStackTop));
        if (top < 0) return;
        if (Read32(kGroupStack + 4 * top) == word) {
            ++musyxPops;
            Write16(FxBaseAddress(word), 0xFFFF);  // ClearFxBase(r28)
            Write32(kStackTop, static_cast<uint32_t>(top - 1));
            freed.push_back(block);
        } else {
            const int32_t n = static_cast<int32_t>(Read32(kDeferredLast)) + 1;
            Write32(kDeferredLast, static_cast<uint32_t>(n));
            Write32(kDeferredWords + 4 * n, word);
            Write32(kDeferredBlocks + 4 * n, block);
        }
        int32_t last = static_cast<int32_t>(Read32(kDeferredLast));
        int32_t i = last;
        while (i >= 0) {
            top = static_cast<int32_t>(Read32(kStackTop));
            if (Read32(kDeferredWords + 4 * i) == Read32(kGroupStack + 4 * top)) {
                ++musyxPops;
                Write16(FxBaseAddress(word), 0xFFFF);  // 80231604: ClearFxBase(r28), the caller's word
                freed.push_back(Read32(kDeferredBlocks + 4 * i));
                Write32(kStackTop, static_cast<uint32_t>(top - 1));
                for (int32_t j = i; j < last; ++j) {
                    Write32(kDeferredWords + 4 * j, Read32(kDeferredWords + 4 * (j + 1)));
                    Write32(kDeferredBlocks + 4 * j, Read32(kDeferredBlocks + 4 * (j + 1)));
                }
                last -= 1;
                Write32(kDeferredLast, static_cast<uint32_t>(last));
                i = last;
                continue;
            }
            --i;
        }
    }

    // The handler of hle/opga/sound_pop.cpp: snapshot, the game's PopGroup, the fix.
    opga_sound_pop::Outcome PopFixed(uint32_t word, uint32_t block) {
        const auto r32 = [this](uint32_t a) { return Read32(a); };
        const auto r16 = [this](uint32_t a) { return Read16(a); };
        const auto w16 = [this](uint32_t a, uint16_t v) { Write16(a, v); };
        const opga_sound_pop::Snapshot before = opga_sound_pop::Take(r32, r16, word);
        Pop(word, block);
        return opga_sound_pop::Apply(before, r32, r16, w16);
    }
};

constexpr uint32_t kA = (0x10u << 23) | 0x04D8;  // group 0x10 (oga2_lufe's word)
constexpr uint32_t kB = (0x0Eu << 23) | 0x0488;  // group 0x0E
constexpr uint32_t kC = (0x56u << 23) | 0x0B45;  // group 0x56

void PopFix() {
    // The plan's case without the fix: A keeps its FX base after the drain popped it.
    {
        FakeGuest g;
        g.Init();
        g.Push(kA);
        g.Push(kB);
        g.Pop(kA, 0x1A);  // not on top: deferred
        Check(g.Base(kA) == 0x04D8 && static_cast<int32_t>(g.Read32(opga_sound_pop::kDeferredLast)) == 0, "game: A deferred");
        g.Pop(kB, 0x1B);  // B popped, then the drain pops A
        Check(static_cast<int32_t>(g.Read32(opga_sound_pop::kStackTop)) == -1 && g.musyxPops == 2 && g.freed.size() == 2,
              "game: both groups popped");
        Check(g.Base(kA) == 0x04D8 && g.Base(kB) == 0xFFFF, "game (no fix): A's FX base is kept: the bug");
    }
    // With the fix.
    {
        FakeGuest g;
        g.Init();
        g.Push(kA);
        g.Push(kB);
        const opga_sound_pop::Outcome first = g.PopFixed(kA, 0x1A);
        Check(first.deferred && first.drained.empty() && g.Base(kA) == 0x04D8, "fix: pop A deferred, nothing written");
        const opga_sound_pop::Outcome second = g.PopFixed(kB, 0x1B);
        Check(!second.deferred && second.drained == std::vector<uint32_t>({kA}) &&
                  second.cleared == std::vector<uint32_t>({kA}),
              "fix: pop B drains A");
        Check(g.Base(kA) == 0xFFFF && g.Base(kB) == 0xFFFF, "fix: A's FX base is 0xFFFF");
    }
    // Deeper: push A B C, pop B, pop A (both deferred), pop C drains B then A.
    {
        FakeGuest g;
        g.Init();
        g.Push(kA);
        g.Push(kB);
        g.Push(kC);
        g.PopFixed(kB, 2);
        g.PopFixed(kA, 1);
        const opga_sound_pop::Outcome last = g.PopFixed(kC, 3);
        Check(last.drained.size() == 2 && g.Base(kA) == 0xFFFF && g.Base(kB) == 0xFFFF && g.Base(kC) == 0xFFFF &&
                  static_cast<int32_t>(g.Read32(opga_sound_pop::kStackTop)) == -1 &&
                  static_cast<int32_t>(g.Read32(opga_sound_pop::kDeferredLast)) == -1,
              "fix: two deferred pops drained in one call");
    }
    // In order: nothing to do.
    {
        FakeGuest g;
        g.Init();
        g.Push(kA);
        g.Push(kB);
        const opga_sound_pop::Outcome b = g.PopFixed(kB, 2);
        const opga_sound_pop::Outcome a = g.PopFixed(kA, 1);
        Check(b.drained.empty() && a.drained.empty() && b.cleared.empty() && g.Base(kA) == 0xFFFF,
              "fix: pops in order change nothing");
    }
    // The append path: the drain clears the caller's base while its group stays pushed; the fix gives it back. (A
    // deferred word equal to the top: here set up by hand.)
    {
        FakeGuest g;
        g.Init();
        g.Push(kA);
        g.Push(kB);
        g.Push(kC);
        g.Write32(opga_sound_pop::kDeferredLast, 0);
        g.Write32(opga_sound_pop::kDeferredWords, kC);
        const opga_sound_pop::Outcome o = g.PopFixed(kA, 1);  // A not on top: appended; the drain pops C
        Check(o.deferred && o.drained == std::vector<uint32_t>({kC}) && o.restored && g.Base(kA) == 0x04D8 &&
                  g.Base(kC) == 0xFFFF,
              "fix: the caller's base given back on the append path");
    }
    // A drained group whose id another pushed word shares keeps its base.
    {
        FakeGuest g;
        g.Init();
        const uint32_t kA2 = (0x10u << 23) | 0x0100;
        g.Push(kA2);
        g.Push(kA);
        g.Push(kB);
        g.PopFixed(kA, 1);
        const opga_sound_pop::Outcome o = g.PopFixed(kB, 2);
        Check(o.drained == std::vector<uint32_t>({kA}) && o.cleared.empty(), "fix: a shared group id is left alone");
    }
}

}  // namespace

int main() {
    g_base = test::RunTempDir("opga_sound_service_tests");
    std::error_code ec;
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base);
    WavParse();
    Resampler();
    Coefficient();
    VanillaThreshold();
    AdxEncode();
    Cues();
    PopFix();
    fs::remove_all(g_base, ec);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("sound service tests passed\n");
    return 0;
}
