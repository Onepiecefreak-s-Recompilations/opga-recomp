// GameCube AX DSP microcode HLE, after Dolphin's AXUCode (Source/Core/Core/HW/DSPHLE/UCodes/AX.cpp, AXStructs.h,
// AXVoice.h; GPL-2.0-or-later). See ax_gc.h.
//
// Frame: 5 ms of 32 kHz, 160 samples per bus. Buses: main L/R/S, AUX A L/R/S, AUX B L/R/S. A voice is one parameter
// block (AXPBGC) in main memory, chained through next_pb; its samples come from ARAM through the DSP accelerator.
// Microcode 0x4e8a8b21 (One Piece Grand Adventure, GOQEAF) has no low-pass filter in its parameter block and uses
// the old mixer-control bits.
#include "ax_gc.h"
#include "ax_gc_itd.h"
#include "audio_categories.h"

#include "ax_internal.h"
#include "runtime_log.h"
#include "mods/sound_service.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

extern "C" uint8_t* OPGA_AramHost(uint32_t* size);

namespace AxDspHle {
namespace {

constexpr uint32_t kSamplesPerMs = 32;
constexpr uint32_t kMsPerFrame = 5;
constexpr uint32_t kSamplesPerFrame = kSamplesPerMs * kMsPerFrame;  // 160
constexpr uint32_t kCmdListWords = 512;
constexpr uint32_t kOldUCode = 0x4e8a8b21u;

// The microcode's mix routing after ConvertMixerControl (Dolphin's AXMixControl, without the AUX C bus).
enum AXMixControl : uint32_t {
    MIX_MAIN_L = 0x000001,
    MIX_MAIN_L_RAMP = 0x000002,
    MIX_MAIN_R = 0x000004,
    MIX_MAIN_R_RAMP = 0x000008,
    MIX_MAIN_S = 0x000010,
    MIX_MAIN_S_RAMP = 0x000020,
    MIX_AUXA_L = 0x000040,
    MIX_AUXA_L_RAMP = 0x000080,
    MIX_AUXA_R = 0x000100,
    MIX_AUXA_R_RAMP = 0x000200,
    MIX_AUXA_S = 0x000400,
    MIX_AUXA_S_RAMP = 0x000800,
    MIX_AUXB_L = 0x001000,
    MIX_AUXB_L_RAMP = 0x002000,
    MIX_AUXB_R = 0x004000,
    MIX_AUXB_R_RAMP = 0x008000,
    MIX_AUXB_S = 0x010000,
    MIX_AUXB_S_RAMP = 0x020000,
};

struct VolumeData {
    uint16_t volume;
    uint16_t volume_delta;
};

struct PBInitialTimeDelay {
    uint16_t on;
    uint16_t addrMemHigh;
    uint16_t addrMemLow;
    uint16_t offsetLeft;
    uint16_t offsetRight;
    uint16_t targetLeft;
    uint16_t targetRight;
};

struct PBUpdate {
    uint16_t pb_offset;
    uint16_t new_value;
};

struct PBVolumeEnvelope {
    int16_t cur_volume;
    int16_t cur_volume_delta;
};

struct PBAudioAddr {
    uint16_t looping;
    uint16_t sample_format;
    uint16_t loop_addr_hi;
    uint16_t loop_addr_lo;
    uint16_t end_addr_hi;
    uint16_t end_addr_lo;
    uint16_t cur_addr_hi;
    uint16_t cur_addr_lo;
};

struct PBADPCMInfo {
    int16_t coefs[16];
    uint16_t gain;
    uint16_t pred_scale;
    int16_t yn1;
    int16_t yn2;
};

struct PBSampleRateConverter {
    uint16_t ratio_hi;
    uint16_t ratio_lo;
    uint16_t cur_addr_frac;
    int16_t last_samples[4];
};

struct PBADPCMLoopInfo {
    uint16_t pred_scale;
    uint16_t yn1;
    uint16_t yn2;
};

struct PBLowPassFilter {
    uint16_t on;
    int16_t yn1;
    uint16_t a0;
    int16_t b0;
};

struct PBMixerGC {
    VolumeData main_left, main_right;
    VolumeData auxA_left, auxA_right;
    VolumeData auxB_left, auxB_right;
    // This order lets the microcode mix (auxB_s, main_s) and (main_s, auxA_s) as pairs.
    VolumeData auxB_surround;
    VolumeData main_surround;
    VolumeData auxA_surround;
};

struct PBUpdatesGC {
    uint16_t num_updates[5];
    uint16_t data_hi;
    uint16_t data_lo;
};

struct PBDpopGC {
    int16_t main_left;
    int16_t auxA_left;
    int16_t auxB_left;
    int16_t main_right;
    int16_t auxA_right;
    int16_t auxB_right;
    int16_t main_surround;
    int16_t auxA_surround;
    int16_t auxB_surround;
};

struct AXPBGC {
    uint16_t next_pb_hi;
    uint16_t next_pb_lo;
    uint16_t this_pb_hi;
    uint16_t this_pb_lo;
    uint16_t src_type;
    uint16_t coef_select;
    uint16_t mixer_control;
    uint16_t running;
    uint16_t is_stream;
    PBMixerGC mixer;
    PBInitialTimeDelay itd;
    PBUpdatesGC updates;
    PBDpopGC dpop;
    PBVolumeEnvelope vol_env;
    uint16_t unknown3[3];
    PBAudioAddr audio_addr;
    PBADPCMInfo adpcm;
    PBSampleRateConverter src;
    PBADPCMLoopInfo adpcm_loop_info;
    PBLowPassFilter lpf;  // not in microcode 0x4e8a8b21's parameter block
    uint16_t loop_counter;
};
static_assert(sizeof(AXPBGC) == 196, "GameCube AX parameter block through loop_counter");
static_assert(offsetof(AXPBGC, audio_addr) == 110, "AXPBGC.audio_addr");
static_assert(offsetof(AXPBGC, lpf) == 186, "AXPBGC.lpf");
static_assert(offsetof(AXPBGC, loop_counter) == 194, "AXPBGC.loop_counter");

// ARAM as the DSP accelerator sees it: aurora's host buffer (hle/opga/ar.cpp), attached while the GameCube AX
// microcode is the configured task (GcAxAttachAram). Null reads as silence.
const uint8_t* g_accelAram = nullptr;
uint32_t g_accelAramSize = 0;

uint8_t ReadAram8(uint32_t addr) {
    // Wraps like Dolphin's ARAM mask (ARAM is a power-of-two 16 MiB).
    return g_accelAram != nullptr && g_accelAramSize != 0 ? g_accelAram[addr & (g_accelAramSize - 1u)] : 0;
}

// DSPHLE's ResampleAudio: polyphase with the DROM coefficient bank, else linear, else 1:1.
template <typename Reader>
inline uint32_t AxResampleAudio(Reader&& readSample, int16_t* out, uint32_t count, int16_t* lastSamples,
                                uint32_t pos, uint32_t ratio, uint16_t srcType, const int16_t* coeffs = nullptr) {
    if (coeffs && srcType == 0) {
        std::array<int16_t, 4> temp{};
        std::memcpy(temp.data(), lastSamples, sizeof(int16_t) * 4);
        uint32_t idx = 4;
        uint32_t readSamples = 0;
        for (uint32_t i = 0; i < count; ++i) {
            pos += ratio;
            while (pos >= 0x10000u) {
                temp[idx++ & 3] = readSample(readSamples++);
                pos -= 0x10000u;
            }

            const uint16_t fracIndex = static_cast<uint16_t>(((pos & 0xffffu) >> 9) << 2);
            const int16_t* c = coeffs + fracIndex;
            const int64_t t0 = temp[idx++ & 3];
            const int64_t t1 = temp[idx++ & 3];
            const int64_t t2 = temp[idx++ & 3];
            const int64_t t3 = temp[idx++ & 3];
            out[i] = ClampS16((t0 * c[0] + t1 * c[1] + t2 * c[2] + t3 * c[3]) >> 15);
        }
        lastSamples[3] = temp[--idx & 3];
        lastSamples[2] = temp[--idx & 3];
        lastSamples[1] = temp[--idx & 3];
        lastSamples[0] = temp[--idx & 3];
        return pos & 0xffffu;
    }

    // SRCTYPE_POLYPHASE (0) without a table and SRCTYPE_LINEAR (1) both degrade to
    // LINEAR; anything else (SRCTYPE_NEAREST or undefined) reads the accelerator 1:1
    // and ignores the ratio, matching DSPHLE's ResampleAudio branch order.
    if (srcType != 0 && srcType != 1) {
        for (uint32_t i = 0; i < count; ++i) {
            out[i] = readSample(i);
        }
        if (count >= 4) {
            std::memcpy(lastSamples, out + count - 4, sizeof(int16_t) * 4);
        }
        return pos;
    }

    std::array<int16_t, 4> temp{};
    std::memcpy(temp.data(), lastSamples, sizeof(int16_t) * 4);
    uint32_t idx = 4;
    uint32_t readSamples = 0;
    for (uint32_t i = 0; i < count; ++i) {
        pos += ratio;
        while (pos >= 0x10000u) {
            temp[idx++ & 3] = readSample(readSamples++);
            pos -= 0x10000u;
        }
        const uint16_t frac = pos & 0xffffu;
        if (frac == 0) {
            out[i] = temp[idx++ & 3];
            idx += 3;
        } else {
            const int32_t s0 = temp[idx++ & 3];
            const int32_t s1 = temp[idx++ & 3];
            idx += 2;
            out[i] = static_cast<int16_t>((s0 * static_cast<uint16_t>(-frac) + s1 * frac) >> 16);
        }
    }
    lastSamples[3] = temp[--idx & 3];
    lastSamples[2] = temp[--idx & 3];
    lastSamples[1] = temp[--idx & 3];
    lastSamples[0] = temp[--idx & 3];
    return pos & 0xffffu;
}

// The DSP accelerator over one parameter block: decodes ADPCM / PCM8 / PCM16 from ARAM and handles loop and end.
class Accelerator {
public:
    void Setup(AXPBGC* pb) {
        m_pb = pb;
        m_start = Hilo(pb->audio_addr.loop_addr_hi, pb->audio_addr.loop_addr_lo) & 0x3fffffffu;
        m_end = Hilo(pb->audio_addr.end_addr_hi, pb->audio_addr.end_addr_lo) & 0x3fffffffu;
        m_current = Hilo(pb->audio_addr.cur_addr_hi, pb->audio_addr.cur_addr_lo) & 0xbfffffffu;
        m_format = pb->audio_addr.sample_format;
        m_gain = static_cast<int16_t>(pb->adpcm.gain);
        m_pred_scale = pb->adpcm.pred_scale & 0x7f;
        m_yn1 = pb->adpcm.yn1;
        m_yn2 = pb->adpcm.yn2;
        m_reads_stopped = false;
    }

    int16_t ReadSample() {
        if (!m_pb || m_reads_stopped) {
            return 0;
        }

        uint16_t raw = CurrentRawSample();
        uint16_t decode = (m_format >> 2) & 3u;
        int16_t value = 0;
        uint8_t step = 2;

        if (decode == 0) {
            raw &= 0xf;
            int32_t nibble = raw >= 8 ? static_cast<int32_t>(raw) - 16 : static_cast<int32_t>(raw);
            const int coef_idx = (m_pred_scale >> 4) & 0x7;
            const int32_t coef1 = m_pb->adpcm.coefs[coef_idx * 2 + 0];
            const int32_t coef2 = m_pb->adpcm.coefs[coef_idx * 2 + 1];
            const int32_t scale = 1 << (m_pred_scale & 0xf);
            const int32_t decoded = scale * nibble + ((0x400 + coef1 * m_yn1 + coef2 * m_yn2) >> 11);
            value = ClampAdpcmS16(decoded);
            m_yn2 = m_yn1;
            m_yn1 = value;
            ++m_current;
            if ((m_end & 0xf) == 0 && m_current == m_end) {
                m_current = m_start + 1;
            } else if ((m_end & 0xf) == 1 && m_current == m_end - 1) {
                m_current = m_start;
            } else if ((m_current & 15) == 0) {
                m_pred_scale = ReadAram8((m_current & ~15u) >> 1) & 0x7f;
                m_current += 2;
                step += 2;
            }
        } else {
            int16_t pcm = static_cast<int16_t>(raw);
            const uint16_t gain_scale = (m_format >> 4) & 3u;
            uint8_t gain_shift = gain_scale == 1 ? 0 : (gain_scale == 2 ? 16 : 11);
            const int coef_idx = (m_pred_scale >> 4) & 0x7;
            const int32_t coef1 = m_pb->adpcm.coefs[coef_idx * 2 + 0];
            const int32_t coef2 = m_pb->adpcm.coefs[coef_idx * 2 + 1];
            value = static_cast<int16_t>(((static_cast<int32_t>(m_gain) * pcm) >> gain_shift) +
                                         ((coef1 * m_yn1) >> gain_shift) +
                                         ((coef2 * m_yn2) >> gain_shift));
            m_yn2 = m_yn1;
            m_yn1 = value;
            if (decode != 1) {
                ++m_current;
            }
        }

        if (m_current == m_end + step - 1) {
            m_current = m_start;
            m_reads_stopped = true;
            if (m_pb->audio_addr.looping) {
                m_pred_scale = m_pb->adpcm_loop_info.pred_scale & 0x7f;
                if (m_pb->is_stream != 1) {
                    m_yn1 = static_cast<int16_t>(m_pb->adpcm_loop_info.yn1);
                    SetYn2(static_cast<int16_t>(m_pb->adpcm_loop_info.yn2));
                } else {
                    SetYn2(m_yn2);
                    // GameCube AX counts the loops of a stream voice.
                    ++m_pb->loop_counter;
                }
            } else {
                m_pb->running = 0;
            }
        }

        // Mirrors DSPAccelerator::SetCurrentAddress's CURRENT_ADDRESS_MASK: keep only the
        // 30-bit ARAM address plus the 0x80000000 write flag.
        m_current &= 0xbfffffffu;

        m_pb->audio_addr.cur_addr_hi = static_cast<uint16_t>(m_current >> 16);
        m_pb->audio_addr.cur_addr_lo = static_cast<uint16_t>(m_current);
        m_pb->adpcm.yn1 = m_yn1;
        m_pb->adpcm.yn2 = m_yn2;
        m_pb->adpcm.pred_scale = m_pred_scale;
        return value;
    }

private:
    void SetYn2(int16_t yn2) {
        m_yn2 = yn2;
        m_reads_stopped = false;
    }

    uint16_t CurrentRawSample() const {
        const uint16_t size = m_format & 3u;
        if (size == 0) {
            uint8_t byte = ReadAram8(m_current >> 1);
            return (m_current & 1) ? (byte & 0xf) : (byte >> 4);
        }
        if (size == 1) {
            return ReadAram8(m_current);
        }
        if (size == 2) {
            return static_cast<uint16_t>((ReadAram8(m_current * 2) << 8) | ReadAram8(m_current * 2 + 1));
        }
        return 0;
    }

    AXPBGC* m_pb = nullptr;
    uint32_t m_start = 0;
    uint32_t m_end = 0;
    uint32_t m_current = 0;
    uint16_t m_format = 0;
    int16_t m_gain = 0;
    int16_t m_yn1 = 0;
    int16_t m_yn2 = 0;
    uint16_t m_pred_scale = 0;
    bool m_reads_stopped = false;
};

bool HasLpf(uint32_t crc) {
    return crc != kOldUCode;
}

enum Cmd : uint16_t {
    CMD_SETUP = 0x00,
    CMD_DL_AND_VOL_MIX = 0x01,
    CMD_PB_ADDR = 0x02,
    CMD_PROCESS = 0x03,
    CMD_MIX_AUXA = 0x04,
    CMD_MIX_AUXB = 0x05,
    CMD_UPLOAD_LRS = 0x06,
    CMD_SET_LR = 0x07,
    CMD_UNK_08 = 0x08,
    CMD_MIX_AUXB_NOWRITE = 0x09,
    CMD_UNK_0A = 0x0A,
    CMD_UNK_0B = 0x0B,
    CMD_UNK_0C = 0x0C,
    CMD_MORE = 0x0D,
    CMD_OUTPUT = 0x0E,
    CMD_END = 0x0F,
    CMD_MIX_AUXB_LR = 0x10,
    CMD_SET_OPPOSITE_LR = 0x11,
    CMD_COMPRESSOR = 0x12,
    CMD_SEND_AUX_AND_MIX = 0x13,
};

enum Bus : size_t {
    kMainL, kMainR, kMainS, kAuxAL, kAuxAR, kAuxAS, kAuxBL, kAuxBR, kAuxBS, kBusCount
};

struct State {
    std::array<std::array<int, kSamplesPerFrame>, kBusCount> bus{};
    std::array<uint16_t, kCmdListWords> cmdList{};
    uint32_t cmdListSize = 0;
    uint16_t compressorPos = 0;
    uint32_t crc = 0;
    const int16_t* coeffs = nullptr;
    // Diagnostics.
    uint64_t frames = 0;
    bool loggedUnknown = false;
    bool loggedFirstVoice = false;
    bool loggedTooLarge = false;
    uint32_t traceListsLeft = 0;
    bool traceInit = false;
    std::array<uint64_t, 24> shapes{};
    uint32_t shapeCount = 0;
    uint64_t voiceMs = 0;     // voice-milliseconds processed with running == 1
    uint64_t pbVisits = 0;    // parameter blocks walked
    uint64_t itdVoiceMs = 0;  // voice-milliseconds mixed with the initial time delay on
    std::array<uint64_t, static_cast<size_t>(AudioCategories::Category::Count)> categoryPeak{};  // since the last report
    std::array<uint64_t, 256> lastClass{};  // per PB slot: the last logged classification
    uint64_t peak = 0;        // largest |main L/R| output sample since the last report
};

State& S() {
    static State state;
    return state;
}

bool TraceEnabled() {
    static const bool trace = std::getenv("OPGA_TRACE_AX") != nullptr;
    return trace;
}

int* BusPtr(Bus bus) {
    return S().bus[bus].data();
}

bool CopyCmdList(uint32_t addr, uint32_t size) {
    State& s = S();
    if (size >= kCmdListWords) {
        if (!s.loggedTooLarge) {
            s.loggedTooLarge = true;
            RT_LOGF(RT_TAG_AUDIO, "AX(GC): command list at 0x%08X is too large (%u words)\n", addr, size);
        }
        return false;
    }
    for (uint32_t i = 0; i < size; ++i) {
        s.cmdList[i] = MixRead16(addr + i * 2u);
    }
    s.cmdListSize = size;
    // Trace: each new shape of list (its command sequence), up to 24 of them.
    uint64_t shape = 1469598103934665603ull;
    for (uint32_t i = 0; i < size && i < 8; ++i) shape = (shape ^ s.cmdList[i]) * 1099511628211ull;
    bool newShape = false;
    if (TraceEnabled() && s.traceListsLeft > 0) {
        newShape = std::find(s.shapes.begin(), s.shapes.begin() + s.shapeCount, shape) == s.shapes.begin() + s.shapeCount;
        if (newShape && s.shapeCount < s.shapes.size()) s.shapes[s.shapeCount++] = shape;
    }
    if (newShape) {
        --s.traceListsLeft;
        std::string words;
        char buf[8];
        for (uint32_t i = 0; i < size && i < 96; ++i) {
            std::snprintf(buf, sizeof(buf), "%04X ", s.cmdList[i]);
            words += buf;
        }
        RT_LOGF(RT_TAG_AUDIO, "AX(GC): command list 0x%08X (%u words): %s\n", addr, size, words.c_str());
    }
    return true;
}

// The parameter block as the microcode stores it: without lpf for the old microcode.
void ReadPB(uint32_t addr, AXPBGC& pb) {
    std::memset(&pb, 0, sizeof(pb));
    auto* words = reinterpret_cast<uint16_t*>(&pb);
    const uint32_t lpfWord = offsetof(AXPBGC, lpf) / 2;
    const uint32_t loopWord = offsetof(AXPBGC, loop_counter) / 2;
    const uint32_t totalWords = sizeof(AXPBGC) / 2;
    if (HasLpf(S().crc)) {
        for (uint32_t i = 0; i < totalWords; ++i) words[i] = MixRead16(addr + i * 2u);
        return;
    }
    for (uint32_t i = 0; i < lpfWord; ++i) words[i] = MixRead16(addr + i * 2u);
    for (uint32_t i = loopWord; i < totalWords; ++i) words[i] = MixRead16(addr + (i - (loopWord - lpfWord)) * 2u);
}

void WritePB(uint32_t addr, const AXPBGC& pb) {
    const auto* words = reinterpret_cast<const uint16_t*>(&pb);
    const uint32_t lpfWord = offsetof(AXPBGC, lpf) / 2;
    const uint32_t loopWord = offsetof(AXPBGC, loop_counter) / 2;
    const uint32_t totalWords = sizeof(AXPBGC) / 2;
    if (HasLpf(S().crc)) {
        for (uint32_t i = 0; i < totalWords; ++i) MixWrite16(addr + i * 2u, words[i]);
        return;
    }
    for (uint32_t i = 0; i < lpfWord; ++i) MixWrite16(addr + i * 2u, words[i]);
    for (uint32_t i = loopWord; i < totalWords; ++i) MixWrite16(addr + (i - (loopWord - lpfWord)) * 2u, words[i]);
}

AXMixControl ConvertMixerControl(uint32_t mixerControl) {
    uint32_t ret = 0;
    if (S().crc == kOldUCode) {
        if (mixerControl & 0x0010) {
            // DPL2 mixing
            ret |= MIX_MAIN_L | MIX_MAIN_R;
            if ((mixerControl & 0x0006) == 0) ret |= MIX_AUXB_L | MIX_AUXB_R;
            if ((mixerControl & 0x0007) == 1) ret |= MIX_AUXA_L | MIX_AUXA_R | MIX_AUXA_S;
        } else {
            ret |= MIX_MAIN_L | MIX_MAIN_R;
            if (mixerControl & 0x0001) ret |= MIX_AUXA_L | MIX_AUXA_R;
            if (mixerControl & 0x0002) ret |= MIX_AUXB_L | MIX_AUXB_R;
            if (mixerControl & 0x0004) {
                ret |= MIX_MAIN_S;
                if (ret & MIX_AUXA_L) ret |= MIX_AUXA_S;
                if (ret & MIX_AUXB_L) ret |= MIX_AUXB_S;
            }
        }
        if (mixerControl & 0x0008) {
            ret |= MIX_MAIN_L_RAMP | MIX_MAIN_R_RAMP | MIX_MAIN_S_RAMP | MIX_AUXA_L_RAMP | MIX_AUXA_R_RAMP |
                   MIX_AUXA_S_RAMP | MIX_AUXB_L_RAMP | MIX_AUXB_R_RAMP | MIX_AUXB_S_RAMP;  // MIX_ALL_RAMPS (no AUX C here)
        }
    } else {
        if (mixerControl & 0x0001) ret |= MIX_MAIN_L;
        if (mixerControl & 0x0002) ret |= MIX_MAIN_R;
        if (mixerControl & 0x0004) ret |= MIX_MAIN_S;
        if (mixerControl & 0x0008) ret |= MIX_MAIN_L_RAMP | MIX_MAIN_R_RAMP | MIX_MAIN_S_RAMP;
        if (mixerControl & 0x0010) ret |= MIX_AUXA_L;
        if (mixerControl & 0x0020) ret |= MIX_AUXA_R;
        if (mixerControl & 0x0040) ret |= MIX_AUXA_L_RAMP | MIX_AUXA_R_RAMP;
        if (mixerControl & 0x0080) ret |= MIX_AUXA_S;
        if (mixerControl & 0x0100) ret |= MIX_AUXA_S_RAMP;
        if (mixerControl & 0x0200) ret |= MIX_AUXB_L;
        if (mixerControl & 0x0400) ret |= MIX_AUXB_R;
        if (mixerControl & 0x0800) ret |= MIX_AUXB_L_RAMP | MIX_AUXB_R_RAMP;
        if (mixerControl & 0x1000) ret |= MIX_AUXB_S;
        if (mixerControl & 0x2000) ret |= MIX_AUXB_S_RAMP;
    }
    return static_cast<AXMixControl>(ret);
}

void MixAdd(int* out, const int16_t* input, uint32_t count, VolumeData& vd, int16_t& dpop, bool ramp) {
    const uint16_t delta = ramp ? vd.volume_delta : 0;
    for (uint32_t i = 0; i < count; ++i) {
        const int16_t sample = ClampS16((static_cast<int64_t>(input[i]) * vd.volume) >> 15);
        out[i] += sample;
        vd.volume = static_cast<uint16_t>(vd.volume + delta);
        dpop = sample;
    }
}

void LowPassFilter(int16_t* samples, uint32_t count, PBLowPassFilter& f) {
    for (uint32_t i = 0; i < count; ++i) {
        f.yn1 = samples[i] = ClampS16((f.a0 * static_cast<int32_t>(samples[i]) + f.b0 * static_cast<int32_t>(f.yn1)) >> 15);
    }
}

const int16_t* VoiceCoefficients(uint16_t coefSelect) {
    const int16_t* base = S().coeffs;
    if (base == nullptr) return nullptr;
    const uint32_t offset = static_cast<uint32_t>(coefSelect) * 0x200u;
    if (offset + 0x200u > kResamplingCoefficientCount) return nullptr;
    return base + offset;
}

// The category of a voice for the overlay's volume sliders (audio_categories.h), from GOQEAF's own sound driver state
// (Ghidra opga, read-only; MusyX-shaped names inferred):
//   - DSP voice table *(u32*)0x803F8D24, count byte 0x803F8D5D, 0xF4-byte records: +0x00 the voice's PB, +0x70 the
//     sample id (0xFFFF for a stream voice, written by hwInitSamplePlayback 8024DB4C).
//   - Stream voices are CRI ADX (or Sofdec) through MusyX streams. The game's LsStream manager (init 80234490) makes six
//     ADXT handles at boot, each owning a fixed 0x1000-sample ARAM ring per channel: slot 0 0x3FF000 / 0x3FE000, slot 1
//     0x3FD000 / 0x3FC000, slot 2 0x3FB000, slot 3 0x3FA000, slot 4 0x3F9000, slot 5 0x3F8000; a movie's handle gets
//     0x3F7000 / 0x3F6000. The slot's work struct (*(u32*)(*(u32*)0x803F8BF0 + 0xC0 + slot * 4)) holds the file id it
//     plays at +0x1C: 0x8000 + n = oga_bgm.afs entry n, 0xA000 + n = eventeng.afs entry n, 0x4000..0x7FFF a memory pack.
//   - Synth voices (sound banks): the synth voice (*(u32*)0x803F8C48 + index * 0x404) +0x11D is 0 when the sequencer
//     started it and 1 for an FX start.
// Music: the sequencer, the movies and the stereo oga_bgm.afs entries (bgm_* 140-192, jing_* / kus_* 409-447 in its name
// table); Voices: the mono oga_bgm.afs entries (per-character clips such as be_ace_1, we_arn_2), eventeng.afs and the
// memory packs ^[inferred: from their names and channel counts]; Effects: FX starts.
namespace {
constexpr uint32_t kVoiceTablePtr = 0x803F8D24, kVoiceCount = 0x803F8D5D, kVoiceRecord = 0xF4;
constexpr uint32_t kSynthTablePtr = 0x803F8C48, kSynthRecord = 0x404;
constexpr uint32_t kLsStreamPtr = 0x803F8BF0;

struct VoiceClass {
    AudioCategories::Category category = AudioCategories::Category::Effects;
    char why[48] = "";
};

AudioCategories::Category ClassifyStreamFile(uint16_t id) {
    using AudioCategories::Category;
    // A mod's sound cue appended to the archive (phase 3 step 10, mods/sound_service.h): its kind.
    if (const std::optional<mods::sound::Kind> kind = mods::sound::StreamKind(id)) {
        return *kind == mods::sound::Kind::Music ? Category::Music
               : *kind == mods::sound::Kind::Effect ? Category::Effects
                                                    : Category::Voices;
    }
    if (id >= 0x8000 && id < 0xA000) {
        const uint32_t n = id - 0x8000u;
        return (n >= 140 && n <= 192) || (n >= 409 && n <= 447) ? Category::Music : Category::Voices;
    }
    if (id >= 0xA000 && id < 0xC000) return Category::Voices;
    if (id >= 0x4000 && id < 0x8000) return Category::Voices;
    return Category::Music;
}

// The voice of record `index` in the voice table; its parameter block is at pbAddr.
VoiceClass ClassifyVoice(uint32_t table, uint32_t index, uint32_t pbAddr) {
    using AudioCategories::Category;
    VoiceClass c;
    const uint32_t rec = table + index * kVoiceRecord;
    if (MixRead16(rec + 0x70) == 0xFFFF) {
        const uint32_t loop = pbAddr + static_cast<uint32_t>(offsetof(AXPBGC, audio_addr) + offsetof(PBAudioAddr, loop_addr_hi));
        const uint32_t ring = Hilo(MixRead16(loop), MixRead16(loop + 2)) & ~0xFFFu;
        if (ring == 0x3F6000 || ring == 0x3F7000) {
            c.category = Category::Music;
            std::snprintf(c.why, sizeof(c.why), "stream: movie");
            return c;
        }
        if (ring < 0x3F8000 || ring > 0x3FF000) {
            c.category = Category::Music;
            std::snprintf(c.why, sizeof(c.why), "stream: ring 0x%06X", ring);
            return c;
        }
        static constexpr uint8_t kSlotOfRing[8] = {5, 4, 3, 2, 1, 1, 0, 0};  // 0x3F8000 .. 0x3FF000
        const uint32_t slot = kSlotOfRing[(ring - 0x3F8000u) >> 12];
        const uint32_t base = MixRead32(kLsStreamPtr);
        const uint32_t work = base != 0 ? MixRead32(base + 0xC0 + slot * 4) : 0;
        const uint16_t id = work != 0 ? MixRead16(work + 0x1C) : 0xFFFF;
        c.category = ClassifyStreamFile(id);
        std::snprintf(c.why, sizeof(c.why), "stream: slot %u file 0x%04X", slot, id);
        return c;
    }
    const uint32_t synth = MixRead32(kSynthTablePtr);
    const uint8_t fx = synth != 0 ? static_cast<uint8_t>(MixRead16(synth + index * kSynthRecord + 0x11C) & 0xFF) : 1;
    c.category = fx == 0 ? Category::Music : Category::Effects;
    std::snprintf(c.why, sizeof(c.why), "synth voice %u: %s", index, fx == 0 ? "sequencer" : "fx");
    return c;
}

// The voices GcAxClassifyVoices found playing, for the command list that follows.
struct ClassifiedVoice {
    uint32_t pb = 0;  // physical address of the parameter block
    VoiceClass voice;
};
std::array<ClassifiedVoice, 128> g_voices;
uint32_t g_voiceCount = 0;

VoiceClass FindVoiceClass(uint32_t pbAddr) {
    for (uint32_t i = 0; i < g_voiceCount; ++i) {
        if (g_voices[i].pb == (pbAddr & 0x1FFFFFFFu)) return g_voices[i].voice;
    }
    VoiceClass c;
    std::snprintf(c.why, sizeof(c.why), "no voice record");
    return c;
}
} // namespace

void ProcessVoice(AXPBGC& pb, std::array<int*, kBusCount>& buffers, uint32_t count, AXMixControl control,
                  AudioCategories::Category category) {
    if (pb.running != 1) return;
    ++S().voiceMs;

    Accelerator accel;
    accel.Setup(&pb);
    std::array<int16_t, kSamplesPerMs> samples{};
    pb.src.cur_addr_frac = static_cast<uint16_t>(AxResampleAudio(
        [&accel](uint32_t) { return accel.ReadSample(); }, samples.data(), count, pb.src.last_samples,
        pb.src.cur_addr_frac, Hilo(pb.src.ratio_hi, pb.src.ratio_lo), pb.src_type, VoiceCoefficients(pb.coef_select)));

    // The volume envelope is signed on the GameCube.
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t volume = pb.vol_env.cur_volume;
        samples[i] = ClampS16((static_cast<int32_t>(samples[i]) * volume) >> 15);
        pb.vol_env.cur_volume = static_cast<int16_t>(static_cast<uint16_t>(pb.vol_env.cur_volume) +
                                                     static_cast<uint16_t>(pb.vol_env.cur_volume_delta));
    }
    if (pb.lpf.on != 0) LowPassFilter(samples.data(), count, pb.lpf);

    // The overlay's category volume, then the per-category peak for the once-a-second log line.
    const int32_t gain = AudioCategories::GainQ15(category);
    uint64_t& catPeak = S().categoryPeak[static_cast<size_t>(category)];
    for (uint32_t i = 0; i < count; ++i) {
        if (gain != 0x8000) samples[i] = ClampS16((static_cast<int32_t>(samples[i]) * gain) >> 15);
        catPeak = std::max<uint64_t>(catPeak, static_cast<uint64_t>(std::abs(static_cast<int32_t>(samples[i]))));
    }

    // Initial time delay: the left buses get the voice delayed by the left shift, the right buses by the right shift
    // (ax_gc_itd.h); surround gets it undelayed.
    const int16_t* leftSamples = samples.data();
    const int16_t* rightSamples = samples.data();
    std::array<int16_t, kSamplesPerMs> itdLeft{}, itdRight{};
    if (pb.itd.on != 0) {
        ++S().itdVoiceMs;
        const uint32_t bufAddr = Hilo(pb.itd.addrMemHigh, pb.itd.addrMemLow);
        int16_t history[AxGcItd::kHistory];
        for (uint32_t i = 0; i < AxGcItd::kHistory; ++i) history[i] = static_cast<int16_t>(MixRead16(bufAddr + i * 2u));
        AxGcItd::Process(samples.data(), itdLeft.data(), itdRight.data(), count, history, pb.itd.offsetLeft,
                         pb.itd.offsetRight, pb.itd.targetLeft, pb.itd.targetRight);
        for (uint32_t i = 0; i < AxGcItd::kHistory; ++i) MixWrite16(bufAddr + i * 2u, static_cast<uint16_t>(history[i]));
        leftSamples = itdLeft.data();
        rightSamples = itdRight.data();
    }

    auto mix = [&](const int16_t* in, uint32_t bit, uint32_t rampBit, Bus bus, VolumeData& vd, int16_t& dpop) {
        if ((control & bit) != 0) MixAdd(buffers[bus], in, count, vd, dpop, (control & rampBit) != 0);
    };
    mix(leftSamples, MIX_MAIN_L, MIX_MAIN_L_RAMP, kMainL, pb.mixer.main_left, pb.dpop.main_left);
    mix(rightSamples, MIX_MAIN_R, MIX_MAIN_R_RAMP, kMainR, pb.mixer.main_right, pb.dpop.main_right);
    mix(samples.data(), MIX_MAIN_S, MIX_MAIN_S_RAMP, kMainS, pb.mixer.main_surround, pb.dpop.main_surround);
    mix(leftSamples, MIX_AUXA_L, MIX_AUXA_L_RAMP, kAuxAL, pb.mixer.auxA_left, pb.dpop.auxA_left);
    mix(rightSamples, MIX_AUXA_R, MIX_AUXA_R_RAMP, kAuxAR, pb.mixer.auxA_right, pb.dpop.auxA_right);
    mix(samples.data(), MIX_AUXA_S, MIX_AUXA_S_RAMP, kAuxAS, pb.mixer.auxA_surround, pb.dpop.auxA_surround);
    mix(leftSamples, MIX_AUXB_L, MIX_AUXB_L_RAMP, kAuxBL, pb.mixer.auxB_left, pb.dpop.auxB_left);
    mix(rightSamples, MIX_AUXB_R, MIX_AUXB_R_RAMP, kAuxBR, pb.mixer.auxB_right, pb.dpop.auxB_right);
    mix(samples.data(), MIX_AUXB_S, MIX_AUXB_S_RAMP, kAuxBS, pb.mixer.auxB_surround, pb.dpop.auxB_surround);
}

// Updates are (word offset, value) pairs in main memory, num_updates[ms] of them per millisecond. The offset counts
// words of the stored parameter block, so for the old microcode an offset past lpf's slot lands four words later in
// AXPBGC.
std::array<PBUpdate, 32> LoadPBUpdates(const AXPBGC& pb) {
    std::array<PBUpdate, 32> updates{};
    const uint32_t addr = Hilo(pb.updates.data_hi, pb.updates.data_lo);
    if (addr == 0) return updates;
    for (size_t i = 0; i < updates.size(); ++i) {
        updates[i].pb_offset = MixRead16(addr + static_cast<uint32_t>(i * 4));
        updates[i].new_value = MixRead16(addr + static_cast<uint32_t>(i * 4 + 2));
    }
    return updates;
}

void ApplyUpdatesForMs(AXPBGC& pb, const std::array<PBUpdate, 32>& updates, uint32_t ms) {
    uint32_t start = 0;
    for (uint32_t i = 0; i < ms; ++i) start += pb.updates.num_updates[i];
    const uint32_t count = pb.updates.num_updates[ms];
    auto* words = reinterpret_cast<uint16_t*>(&pb);
    constexpr uint32_t lpfWord = offsetof(AXPBGC, lpf) / 2;
    constexpr uint32_t lpfWords = sizeof(PBLowPassFilter) / 2;
    for (uint32_t i = start; i < start + count && i < updates.size(); ++i) {
        uint32_t offset = updates[i].pb_offset;
        if (!HasLpf(S().crc) && offset >= lpfWord) offset += lpfWords;
        if (offset < sizeof(AXPBGC) / 2) words[offset] = updates[i].new_value;
    }
}

void TraceVoice(uint32_t addr, const AXPBGC& pb) {
    State& s = S();
    if (pb.running != 1) return;
    const bool trace = TraceEnabled();
    if (s.loggedFirstVoice && !trace) return;
    s.loggedFirstVoice = true;
    RT_LOGF(RT_TAG_AUDIO,
            "AX(GC): voice pb 0x%08X fmt 0x%X loop %u stream %u cur 0x%08X end 0x%08X ratio 0x%08X src %u ctl 0x%04X "
            "vol %04X/%04X env %04X\n",
            addr, pb.audio_addr.sample_format, pb.audio_addr.looping, pb.is_stream,
            Hilo(pb.audio_addr.cur_addr_hi, pb.audio_addr.cur_addr_lo),
            Hilo(pb.audio_addr.end_addr_hi, pb.audio_addr.end_addr_lo), Hilo(pb.src.ratio_hi, pb.src.ratio_lo),
            pb.src_type, pb.mixer_control, pb.mixer.main_left.volume, pb.mixer.main_right.volume,
            static_cast<uint16_t>(pb.vol_env.cur_volume));
}

void ProcessPBList(uint32_t pbAddr) {
    uint32_t guard = 0;
    while (pbAddr != 0 && guard++ < 256) {
        AXPBGC pb{};
        ReadPB(pbAddr, pb);
        ++S().pbVisits;
        if (TraceEnabled() || !S().loggedFirstVoice) TraceVoice(pbAddr, pb);
        std::array<int*, kBusCount> buffers{};
        for (size_t b = 0; b < kBusCount; ++b) buffers[b] = S().bus[b].data();
        const AXMixControl control = ConvertMixerControl(pb.mixer_control);
        // Classify once per frame; log each PB's class when it changes (the evidence for the category sliders).
        const VoiceClass vclass = pb.running == 1 ? FindVoiceClass(pbAddr) : VoiceClass{};
        if (pb.running == 1) {
            uint64_t& last = S().lastClass[(pbAddr >> 6) & 0xFF];
            uint64_t key = 1469598103934665603ull ^ pbAddr;  // FNV-1a over the PB address and the reason
            for (const char* p = vclass.why; *p != '\0'; ++p) key = (key ^ static_cast<uint8_t>(*p)) * 1099511628211ull;
            if (key != last) {
                last = key;
                RT_LOGF(RT_TAG_AUDIO, "AX(GC): voice pb 0x%08X -> %s (%s)\n", pbAddr, AudioCategories::Name(vclass.category), vclass.why);
            }
        }
        const uint32_t totalUpdates = pb.updates.num_updates[0] + pb.updates.num_updates[1] +
                                      pb.updates.num_updates[2] + pb.updates.num_updates[3] +
                                      pb.updates.num_updates[4];
        const auto updates = totalUpdates != 0 ? LoadPBUpdates(pb) : std::array<PBUpdate, 32>{};
        // OPGA_TEST_ITD="<left>,<right>" (testing only): turns the initial time delay on for every effects voice with
        // these shifts, so a capture shows the right channel lagging the left by right - left samples.
        static const int testItd = [] {
            const char* v = std::getenv("OPGA_TEST_ITD");
            unsigned l = 0, r = 0;
            return v != nullptr && std::sscanf(v, "%u,%u", &l, &r) == 2 ? static_cast<int>((l & 0xFF) << 8 | (r & 0xFF)) : -1;
        }();
        if (testItd >= 0 && pb.running == 1 && vclass.category == AudioCategories::Category::Effects && pb.itd.on == 0) {
            pb.itd.on = 1;
            pb.itd.offsetLeft = pb.itd.targetLeft = static_cast<uint16_t>(testItd >> 8);
            pb.itd.offsetRight = pb.itd.targetRight = static_cast<uint16_t>(testItd & 0xFF);
        }
        for (uint32_t ms = 0; ms < kMsPerFrame; ++ms) {
            if (totalUpdates != 0) ApplyUpdatesForMs(pb, updates, ms);
            ProcessVoice(pb, buffers, kSamplesPerMs, control, vclass.category);
            for (int*& p : buffers) p += kSamplesPerMs;
        }
        WritePB(pbAddr, pb);
        pbAddr = Hilo(pb.next_pb_hi, pb.next_pb_lo);
    }
}

void SetupProcessing(uint32_t initAddr) {
    for (size_t i = 0; i < kBusCount; ++i) {
        const uint32_t base = initAddr + static_cast<uint32_t>(i * 6);
        const int32_t value = static_cast<int32_t>((static_cast<uint32_t>(MixRead16(base)) << 16) | MixRead16(base + 2));
        const int16_t delta = static_cast<int16_t>(MixRead16(base + 4));
        int* buffer = S().bus[i].data();
        for (uint32_t j = 0; j < kSamplesPerFrame; ++j) buffer[j] = value == 0 ? 0 : value + static_cast<int32_t>(j) * delta;
    }
}

void ReadS32(uint32_t addr, int* dst) {
    ReadGuestS32Buffer(addr, dst, kSamplesPerFrame);
}

void WriteS32(uint32_t addr, const int* src) {
    WriteGuestS32Buffer(addr, src, kSamplesPerFrame);
}

void DownloadAndMixWithVolume(uint32_t addr, uint16_t volMain, uint16_t volAuxA, uint16_t volAuxB) {
    // As DSPHLE does it: each of the three groups reads the same three 160-sample blocks at addr.
    const Bus groups[3][3] = {{kMainL, kMainR, kMainS}, {kAuxAL, kAuxAR, kAuxAS}, {kAuxBL, kAuxBR, kAuxBS}};
    const uint16_t volumes[3] = {volMain, volAuxA, volAuxB};
    std::array<int, kSamplesPerFrame> in{};
    for (uint32_t g = 0; g < 3; ++g) {
        for (uint32_t j = 0; j < 3; ++j) {
            ReadS32(addr + j * kSamplesPerFrame * 4u, in.data());
            int* out = BusPtr(groups[g][j]);
            for (uint32_t k = 0; k < kSamplesPerFrame; ++k) {
                out[k] += static_cast<int32_t>((static_cast<int64_t>(in[k]) * volumes[g]) >> 15);
            }
        }
    }
}

void MixAUXSamples(int auxId, uint32_t writeAddr, uint32_t readAddr) {
    const Bus aux[2][3] = {{kAuxAL, kAuxAR, kAuxAS}, {kAuxBL, kAuxBR, kAuxBS}};
    if (writeAddr != 0) {
        for (uint32_t j = 0; j < 3; ++j) WriteS32(writeAddr + j * kSamplesPerFrame * 4u, BusPtr(aux[auxId][j]));
    }
    const Bus main[3] = {kMainL, kMainR, kMainS};
    std::array<int, kSamplesPerFrame> in{};
    for (uint32_t j = 0; j < 3; ++j) {
        ReadS32(readAddr + j * kSamplesPerFrame * 4u, in.data());
        int* out = BusPtr(main[j]);
        for (uint32_t k = 0; k < kSamplesPerFrame; ++k) out[k] += in[k];
    }
}

void UploadLRS(uint32_t dst) {
    WriteS32(dst, BusPtr(kMainL));
    WriteS32(dst + kSamplesPerFrame * 4u, BusPtr(kMainR));
    WriteS32(dst + 2 * kSamplesPerFrame * 4u, BusPtr(kMainS));
}

void SetMainLR(uint32_t src) {
    std::array<int, kSamplesPerFrame> in{};
    ReadS32(src, in.data());
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        BusPtr(kMainL)[i] = in[i];
        BusPtr(kMainR)[i] = in[i];
        BusPtr(kMainS)[i] = 0;
    }
}

void SetOppositeLR(uint32_t src) {
    std::array<int, kSamplesPerFrame> in{};
    ReadS32(src, in.data());
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        BusPtr(kMainL)[i] = -in[i];
        BusPtr(kMainR)[i] = in[i];
        BusPtr(kMainS)[i] = 0;
    }
}

void MixAUXBLR(uint32_t upload, uint32_t download) {
    WriteS32(upload, BusPtr(kAuxBL));
    WriteS32(upload + kSamplesPerFrame * 4u, BusPtr(kAuxBR));
    std::array<int, kSamplesPerFrame> in{};
    ReadS32(download, in.data());
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        BusPtr(kAuxBL)[i] = in[i];
        BusPtr(kMainL)[i] += in[i];
    }
    ReadS32(download + kSamplesPerFrame * 4u, in.data());
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        BusPtr(kAuxBR)[i] = in[i];
        BusPtr(kMainR)[i] -= in[i];
    }
}

void SendAUXAndMix(uint32_t auxaLrsUp, uint32_t auxbSUp, uint32_t mainLDl, uint32_t mainRDl, uint32_t auxbLDl,
                   uint32_t auxbRDl) {
    WriteS32(auxaLrsUp, BusPtr(kAuxAL));
    WriteS32(auxaLrsUp + kSamplesPerFrame * 4u, BusPtr(kAuxAR));
    WriteS32(auxaLrsUp + 2 * kSamplesPerFrame * 4u, BusPtr(kAuxAS));
    WriteS32(auxbSUp, BusPtr(kAuxBS));
    const Bus dst[4] = {kMainL, kMainR, kAuxBL, kAuxBR};
    const uint32_t src[4] = {mainLDl, mainRDl, auxbLDl, auxbRDl};
    std::array<int, kSamplesPerFrame> in{};
    for (uint32_t i = 0; i < 4; ++i) {
        ReadS32(src[i], in.data());
        int* out = BusPtr(dst[i]);
        for (uint32_t k = 0; k < kSamplesPerFrame; ++k) out[k] += in[k];
    }
}

void RunCompressor(uint16_t threshold, uint16_t releaseFrames, uint32_t tableAddr) {
    State& s = S();
    bool triggered = false;
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        if (std::abs(BusPtr(kMainL)[i]) > threshold || std::abs(BusPtr(kMainR)[i]) > threshold) {
            triggered = true;
            break;
        }
    }
    constexpr uint32_t kFrameBytes = kSamplesPerFrame * 2;
    constexpr uint32_t kAttackEntries = 11;
    uint32_t tableOffset = 0;
    if (triggered) {
        tableOffset = s.compressorPos * kFrameBytes;
        s.compressorPos = releaseFrames;
    } else if (s.compressorPos != 0) {
        --s.compressorPos;
        tableOffset = (kAttackEntries + s.compressorPos) * kFrameBytes;
    } else {
        return;
    }
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        const uint16_t coef = MixRead16(tableAddr + tableOffset + i * 2u);
        BusPtr(kMainL)[i] = static_cast<int>((static_cast<int64_t>(BusPtr(kMainL)[i]) * coef) >> 15);
        BusPtr(kMainR)[i] = static_cast<int>((static_cast<int64_t>(BusPtr(kMainR)[i]) * coef) >> 15);
    }
}

// lr: 160 big-endian stereo frames, right then left. surround: 160 big-endian s32.
void OutputSamples(uint32_t lrAddr, uint32_t surroundAddr) {
    WriteS32(surroundAddr, BusPtr(kMainS));
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        MixWrite16(lrAddr + i * 4u, static_cast<uint16_t>(ClampS16(BusPtr(kMainR)[i])));
        MixWrite16(lrAddr + i * 4u + 2u, static_cast<uint16_t>(ClampS16(BusPtr(kMainL)[i])));
    }
    State& s = S();
    for (uint32_t i = 0; i < kSamplesPerFrame; ++i) {
        s.peak = std::max<uint64_t>(s.peak, static_cast<uint64_t>(std::abs(ClampS16(BusPtr(kMainL)[i]))));
        s.peak = std::max<uint64_t>(s.peak, static_cast<uint64_t>(std::abs(ClampS16(BusPtr(kMainR)[i]))));
    }
    // Every 200 frames (1 s): output frames, parameter blocks walked, voice-milliseconds mixed, output peak.
    if (++s.frames % 200 == 0) {
        RT_LOGF(RT_TAG_AUDIO, "AX(GC): %llu frames, %llu PBs, %llu voice-ms, peak %llu, itd voice-ms %llu\n",
                static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(s.pbVisits),
                static_cast<unsigned long long>(s.voiceMs), static_cast<unsigned long long>(s.peak),
                static_cast<unsigned long long>(s.itdVoiceMs));
        // Per-category voice peak after the category volume: which sliders the sound of this second answered to.
        RT_LOGF(RT_TAG_AUDIO, "AX(GC): categories music %llu effects %llu voices %llu (volume %.2f %.2f %.2f)\n",
                static_cast<unsigned long long>(s.categoryPeak[0]), static_cast<unsigned long long>(s.categoryPeak[1]),
                static_cast<unsigned long long>(s.categoryPeak[2]),
                AudioCategories::Volume(AudioCategories::Category::Music),
                AudioCategories::Volume(AudioCategories::Category::Effects),
                AudioCategories::Volume(AudioCategories::Category::Voices));
        s.categoryPeak = {};
        s.peak = 0;
    }
}

void ReportUnknown(uint16_t cmd, uint32_t word) {
    State& s = S();
    if (s.loggedUnknown) return;
    s.loggedUnknown = true;
    RT_LOGF(RT_TAG_AUDIO, "AX(GC): unknown command 0x%04X at word %u; ending the command list\n", cmd, word);
}

} // namespace

bool IsGameCubeAxUCode(uint32_t crc) {
    // GOQEAF's AX microcode (0x19E0 bytes at 0x80354840). Other GameCube AX hashes would go here once a game needs them.
    return crc == kOldUCode;
}

void GcAxAttachAram(bool attach) {
    if (!attach) {
        g_accelAram = nullptr;
        g_accelAramSize = 0;
        return;
    }
    uint32_t size = 0;
    uint8_t* host = OPGA_AramHost(&size);
    g_accelAramSize = host ? size : 0;
    g_accelAram = host;
    RT_LOGF(RT_TAG_AUDIO, "AX(GC): accelerator reads ARAM (%u MiB)\n", size >> 20);
}

void GcAxReset() {
    State& s = S();
    for (auto& bus : s.bus) bus.fill(0);
    s.cmdListSize = 0;
    s.compressorPos = 0;
    if (!s.traceInit) {
        s.traceInit = true;
        s.traceListsLeft = TraceEnabled() ? 24 : 0;
    }
}

void GcAxClassifyVoices() {
    g_voiceCount = 0;
    const uint32_t table = MixRead32(kVoiceTablePtr);
    if (table == 0) return;
    const uint32_t count = std::min<uint32_t>(MixRead16(kVoiceCount - 1) & 0xFFu, static_cast<uint32_t>(g_voices.size()));
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t pb = MixRead32(table + i * kVoiceRecord);
        if (pb == 0 || MixRead16(pb + static_cast<uint32_t>(offsetof(AXPBGC, running))) != 1) continue;
        g_voices[g_voiceCount++] = {pb & 0x1FFFFFFFu, ClassifyVoice(table, i, pb)};
    }
}

void GcAxRunCommandList(uint32_t addr, uint16_t sizeWords, uint32_t ucodeCrc, const int16_t* coeffs) {
    State& s = S();
    if (!s.traceInit) GcAxReset();
    s.crc = ucodeCrc;
    s.coeffs = coeffs;
    if (!CopyCmdList(addr, sizeWords)) return;

    uint32_t pbAddr = 0;
    uint32_t idx = 0;
    uint32_t moreHops = 0;
    auto word = [&]() -> uint16_t { return idx < s.cmdListSize ? s.cmdList[idx++] : (idx++, uint16_t{0}); };
    auto address = [&]() -> uint32_t {
        const uint16_t hi = word();
        const uint16_t lo = word();
        return Hilo(hi, lo);
    };
    bool end = false;
    while (!end) {
        if (idx >= s.cmdListSize) break;  // ran off the end without CMD_END
        const uint32_t at = idx;
        const uint16_t cmd = word();
        switch (cmd) {
        case CMD_SETUP: SetupProcessing(address()); break;
        case CMD_DL_AND_VOL_MIX: {
            const uint32_t a = address();
            const uint16_t vMain = word();
            const uint16_t vAuxA = word();
            const uint16_t vAuxB = word();
            DownloadAndMixWithVolume(a, vMain, vAuxA, vAuxB);
            break;
        }
        case CMD_PB_ADDR: pbAddr = address(); break;
        case CMD_PROCESS: ProcessPBList(pbAddr); break;
        case CMD_MIX_AUXA:
        case CMD_MIX_AUXB: {
            const uint32_t write = address();
            const uint32_t read = address();
            MixAUXSamples(cmd - CMD_MIX_AUXA, write, read);
            break;
        }
        case CMD_UPLOAD_LRS: UploadLRS(address()); break;
        case CMD_SET_LR: SetMainLR(address()); break;
        case CMD_UNK_08: idx += 10; break;
        case CMD_MIX_AUXB_NOWRITE: MixAUXSamples(1, 0, address()); break;
        case CMD_UNK_0A:
        case CMD_UNK_0B:
        case CMD_UNK_0C: break;
        case CMD_MORE: {
            const uint32_t a = address();
            const uint16_t size = word();
            if (++moreHops > 64 || !CopyCmdList(a, size)) {
                end = true;
                break;
            }
            idx = 0;
            break;
        }
        case CMD_OUTPUT: {
            const uint32_t surround = address();
            const uint32_t lr = address();
            OutputSamples(lr, surround);
            break;
        }
        case CMD_END: end = true; break;
        case CMD_MIX_AUXB_LR: {
            const uint32_t up = address();
            const uint32_t down = address();
            MixAUXBLR(up, down);
            break;
        }
        case CMD_SET_OPPOSITE_LR: SetOppositeLR(address()); break;
        case CMD_COMPRESSOR: {
            const uint16_t threshold = word();
            const uint16_t frames = word();
            RunCompressor(threshold, frames, address());
            break;
        }
        case CMD_SEND_AUX_AND_MIX: {
            uint32_t a[6];
            for (uint32_t& v : a) v = address();
            SendAUXAndMix(a[0], a[1], a[2], a[3], a[4], a[5]);
            break;
        }
        default:
            ReportUnknown(cmd, at);
            end = true;
            break;
        }
    }
}

} // namespace AxDspHle
