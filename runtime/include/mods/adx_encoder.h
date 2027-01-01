#pragma once

// WAV in, CRI ADX out (docs/mod-system-phase3.md F12 and step 10; design 11.2): the encoder of the sound service
// (mods/sound_service.h). Pure C++ on bytes, no guest.
//
// Input: RIFF WAVE, 16-bit PCM (format 1, or 0xFFFE with the PCM sub-format), mono or stereo, any rate. Nothing else is
// read in phase 3 (decision 3: FLAC and OGG later).
//
// Resample: to 48,000 Hz, the rate of every ADX on the disc (vault references/afs "Entry groups") and of the LsStream
// slots, with a windowed sinc (Blackman, 32 taps a side, the cutoff at 0.95 of the lower Nyquist).
//
// ADX as the game's decoder reads it (Ghidra opga, read-only, 2027-01-01; vault references/afs "ADX header checks in
// main.dol" and "How the decoder rebuilds a sample"):
//   - the header of the disc's entries: u16 +0 0x8000, u16 +2 the copyright offset (data at +2 + 4, "(c)CRI" in the six
//     bytes before it), +4 encoding 3, +5 block 0x12, +6 4 bits, +7 channels, +8 u32 rate, +0xC u32 samples, +0x10 u16
//     cutoff 500, +0x12 version 4, +0x13 flags 0 (no key), +0x14 u32 0, +0x18 the history words (zero: the encoder
//     starts from silence), the loop block at +0x20 (v4) when the sound loops;
//   - frames of 18 bytes per channel (stereo: L then R): a big-endian scale word whose low 13 bits are scale - 1
//     (ADX_DecodeMono4 802A8528: ((raw ^ key) & 0x1FFF) + 1), then 32 signed nibbles, high nibble first;
//   - a sample is nibble * scale + ((c1 * h1 + c2 * h2) >> 12), clamped to s16, and the clamped value is the next
//     history; c1, c2 come from the cutoff and the rate in single precision, truncated toward zero (ADX_GetCoefficient
//     802A1CB8: 7400 and -3342 for 500 Hz at 48,000 Hz);
//   - the stream ends at the header's sample count (or on a 0x8001 frame); a sound that does not loop ends with the
//     disc's end frame 0x8001 0x000E and 14 zero bytes, a looping one is padded to a sector with zeros, as on the disc.
//   - Loop (version 4 block at +0x20, read by ADX_DecodeInfoLoop 802A18C8 when u16 +2 >= 0x38): +0x22 s16 loop count 1,
//     +0x24 u32 loop type 1, +0x28 loop start sample, +0x2C its byte, +0x30 loop end sample, +0x34 its byte. As on the
//     disc (bgm_tours: data at 0x7CC, the loop start byte 0x223000), the loop start is a frame start and the data
//     offset is chosen so its byte is on a sector (0x800): the stream reader seeks by sectors ^[inferred].

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mods::sound {

inline constexpr uint32_t kAdxRate = 48000;
inline constexpr uint16_t kAdxCutoff = 500;
inline constexpr uint32_t kAdxFrameBytes = 18;
inline constexpr uint32_t kAdxFrameSamples = 32;

// Interleaved 16-bit samples.
struct Pcm {
    uint32_t rate = 0;
    uint16_t channels = 0;
    std::vector<int16_t> samples;  // frames * channels

    size_t Frames() const { return channels == 0 ? 0 : samples.size() / channels; }
};

// A WAV file's PCM; nullopt (and `error`) when it is not 16-bit PCM mono or stereo.
std::optional<Pcm> ReadWav(const uint8_t* data, size_t size, std::string* error = nullptr);
std::optional<Pcm> ReadWavFile(const std::filesystem::path& path, std::string* error = nullptr);
// A 16-bit PCM WAV (tests and fixtures).
std::vector<uint8_t> WriteWav(const Pcm& pcm);

// The same sound at `rate` (the windowed sinc above); the input when the rates match.
Pcm Resample(const Pcm& in, uint32_t rate);
// Mono to stereo (both channels the same), stereo to mono (the mean), or the input.
Pcm Remix(const Pcm& in, uint16_t channels);
// Each sample times `gain`, clamped to s16.
void ApplyGain(Pcm& pcm, double gain);

// The decoder's prediction coefficients for a cutoff and a rate (ADX_GetCoefficient 802A1CB8).
struct AdxCoefficients {
    int32_t c1 = 0;
    int32_t c2 = 0;
};
AdxCoefficients Coefficients(uint16_t cutoff, uint32_t rate);

struct AdxLoop {
    bool on = false;
    uint64_t start = 0;  // the first sample of the loop (rounded down to a frame start)
    uint64_t end = 0;    // the sample after the loop's last; 0: the end of the sound
};

struct AdxInfo {
    uint32_t dataOffset = 0;
    uint32_t samples = 0;
    uint16_t channels = 0;
    uint32_t loopStart = 0, loopEnd = 0;  // samples, when the sound loops
    uint32_t loopStartByte = 0, loopEndByte = 0;
};

// The ADX of `pcm` (any rate the header can hold; the service gives 48,000 Hz, 1 or 2 channels).
std::vector<uint8_t> EncodeAdx(const Pcm& pcm, const AdxLoop& loop = {}, AdxInfo* info = nullptr);

}  // namespace mods::sound
