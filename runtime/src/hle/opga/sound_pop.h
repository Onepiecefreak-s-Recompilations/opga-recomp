// The MusyX deferred group pop fix, as pure logic over guest memory (hle/opga/sound_pop.cpp binds it; the unit test
// opga_sound_service_tests runs it on a fake guest). docs/mod-system-design.md 9.6.1 and 11.2; docs/mod-system-phase3.md
// step 10; vault references/musyx-banks "Push, pop and the resource table".
//
// SoundBank::PopGroup(word, block) 80231520 (Ghidra opga, read-only, 2027-01-01):
//   - the group stack 0x80369858 (words), top index 0x803F84D0 (-1: empty); "on top" is a full 32-bit compare of
//     stack[top] with the word (80231558-80231564);
//   - on top: sndPopGroup 8024601C (no argument: MusyX pops its own stack), ClearFxBase(word) 80232730, top - 1, the block
//     freed (8023156C-80231598);
//   - otherwise the word and block are appended to the deferred lists 0x80369818 / 0x803697D8 (16 slots each, no bound
//     check), whose last index is 0x803F84D4 (-1: empty; 802315A0-802315BC);
//   - then, on both paths, the drain (802315C0-80231718): from the last deferred entry down, an entry equal to stack[top]
//     is popped (sndPopGroup), its block freed, top - 1, the later entries shifted down and the last index - 1, and the
//     scan starts again until a pass finds nothing. There the call is ClearFxBase(r28) at 80231604, r28 being the
//     caller's word, not the drained one: the drained group keeps its FX base (IsFxLoaded 802326E0 says loaded), and on
//     the append path a drain would clear the caller's own base while its group stays pushed.
//   - ClearFxBase(word) 80232730: u16 0x80369900 + 2 * ((word >> 23) & 0x1FF) = 0xFFFF.
//
// The fix around the game's code: snapshot the deferred words and the caller's FX base, run PopGroup, then clear the FX
// base of every drained word (one of the snapshot that is no longer listed) and give the caller's base back when the
// caller's word is still deferred (its group is still pushed). A base is left alone while another listed or pushed word
// has the same group.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace opga_sound_pop {

inline constexpr uint32_t kGroupStack = 0x80369858;
inline constexpr uint32_t kStackTop = 0x803F84D0;      // s32 index of the top word, -1 empty
inline constexpr uint32_t kDeferredWords = 0x80369818;
inline constexpr uint32_t kDeferredBlocks = 0x803697D8;
inline constexpr uint32_t kDeferredLast = 0x803F84D4;  // s32 index of the last deferred entry, -1 empty
inline constexpr uint32_t kFxBase = 0x80369900;        // u16[512]
inline constexpr uint32_t kDeferredSlots = 16;
inline constexpr uint32_t kStackSlots = 42;

inline uint32_t FxBaseAddress(uint32_t word) { return kFxBase + 2u * ((word >> 23) & 0x1FFu); }

// The words of a list whose last index is at `lastAddress` (clamped to `slots`).
template <typename Read32>
std::vector<uint32_t> ListWords(Read32 read32, uint32_t base, uint32_t lastAddress, uint32_t slots) {
    const int32_t last = static_cast<int32_t>(read32(lastAddress));
    std::vector<uint32_t> words;
    for (int32_t i = 0; i <= last && i < static_cast<int32_t>(slots); ++i) words.push_back(read32(base + 4u * i));
    return words;
}

struct Snapshot {
    uint32_t word = 0;
    std::vector<uint32_t> deferred;
    uint16_t callerBase = 0;
};

template <typename Read32, typename Read16>
Snapshot Take(Read32 read32, Read16 read16, uint32_t word) {
    return {word, ListWords(read32, kDeferredWords, kDeferredLast, kDeferredSlots), read16(FxBaseAddress(word))};
}

struct Outcome {
    std::vector<uint32_t> drained;  // deferred words the call popped
    bool deferred = false;          // the caller's word was appended (not on top)
    std::vector<uint32_t> cleared;  // the words whose FX base the fix cleared
    bool restored = false;          // the caller's base was given back
};

// After the game's PopGroup: the fix's writes.
template <typename Read32, typename Read16, typename Write16>
Outcome Apply(const Snapshot& before, Read32 read32, Read16 read16, Write16 write16) {
    Outcome out;
    std::vector<uint32_t> after = ListWords(read32, kDeferredWords, kDeferredLast, kDeferredSlots);
    std::vector<uint32_t> left = after;
    for (uint32_t word : before.deferred) {
        const auto found = std::find(left.begin(), left.end(), word);
        if (found != left.end()) left.erase(found);
        else out.drained.push_back(word);
    }
    // `left` now holds what the call appended: the caller's word on the deferred path.
    out.deferred = std::find(left.begin(), left.end(), before.word) != left.end();
    if (out.drained.empty()) return out;
    const std::vector<uint32_t> stack = ListWords(read32, kGroupStack, kStackTop, kStackSlots);
    const auto groupInUse = [&](uint32_t word) {
        const uint32_t group = (word >> 23) & 0x1FFu;
        for (uint32_t other : stack) {
            if (((other >> 23) & 0x1FFu) == group) return true;
        }
        for (uint32_t other : after) {
            if (((other >> 23) & 0x1FFu) == group) return true;
        }
        return false;
    };
    for (uint32_t word : out.drained) {
        if (groupInUse(word)) continue;
        write16(FxBaseAddress(word), 0xFFFF);
        out.cleared.push_back(word);
    }
    // The drain's ClearFxBase(caller's word) hit a group that is still pushed: give its base back.
    if (out.deferred && read16(FxBaseAddress(before.word)) != before.callerBase) {
        write16(FxBaseAddress(before.word), before.callerBase);
        out.restored = true;
    }
    return out;
}

}  // namespace opga_sound_pop
