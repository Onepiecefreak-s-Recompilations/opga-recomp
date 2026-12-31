// OPGA_TEST_MODRAM=1 (runtime/include/mods/mod_ram.h, namespace test; docs/mod-system-phase3.md step 1, the R6c check
// of design 11.3 rebuilt): the runtime's DMA-style copies and the game's CMPR / C4 / C8 textures go through mod RAM, so a
// run to the title shows that mod RAM holds what is written to it in every window and that the GX, DVD, ARAM and AI
// paths take addresses in it. Off (the default) every hook is one test of a cached flag.
#include "mods/mod_ram.h"

#include "guest_flat_memory.h"
#include "gx_guest_write.h"
#include "memory.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mods::modram::test {
namespace {

constexpr const char* kOwner = "runtime:modram-test";

struct Kind {
    const char* name;
    uint32_t blockSize;
    uint32_t block = 0;  // cached window
    uint64_t count = 0, bytes = 0, mismatches = 0;
};

struct TextureCopy {
    uint32_t copy = 0;  // cached window
    uint32_t size = 0;
};

struct State {
    std::mutex mutex;
    Kind kinds[3] = {{"dvd", 0x80000u}, {"arq", 0x40000u}, {"ai", 0x10000u}};
    uint32_t textureBlock = 0, textureUsed = 0;
    static constexpr uint32_t kTextureBlockSize = 0x200000u;
    std::unordered_map<uint32_t, TextureCopy> textures;  // by the source's cached address
    uint64_t texturesMoved = 0, textureBytes = 0, texturesReused = 0, texturesRefreshed = 0, texturesSkipped = 0,
             textureMismatches = 0;
    std::chrono::steady_clock::time_point lastSummary{};
    uint32_t mismatchLines = 0;
};

State& S() {
    static State state;
    return state;
}

// The three guest views of a mod RAM byte. With the flat mapping (every desktop build) they are separate views of the
// one backing store, which is what the check is about; otherwise the checked path.
bool FlatViews() {
    return GuestFlat::IsActive() && !GuestFlat::RequiresCheckedAccess();
}

void WriteView(uint32_t address, const uint8_t* data, size_t size) {
    if (FlatViews()) {
        std::memcpy(MKW_FLAT_GUEST_BASE + address, data, size);
        return;
    }
    for (size_t i = 0; i < size; ++i) Memory::Write8(address + static_cast<uint32_t>(i), data[i]);
}

bool SameAsView(uint32_t address, const uint8_t* data, size_t size) {
    if (FlatViews()) return std::memcmp(MKW_FLAT_GUEST_BASE + address, data, size) == 0;
    for (size_t i = 0; i < size; ++i) {
        if (Memory::Read8(address + static_cast<uint32_t>(i)) != data[i]) return false;
    }
    return true;
}

void ReadView(uint32_t address, uint8_t* out, size_t size) {
    if (FlatViews()) {
        std::memcpy(out, MKW_FLAT_GUEST_BASE + address, size);
        return;
    }
    for (size_t i = 0; i < size; ++i) out[i] = Memory::Read8(address + static_cast<uint32_t>(i));
}

// Written through the cached window, compared through all three; true when they all hold `data`.
bool Through(uint32_t cached, const uint8_t* data, size_t size) {
    WriteView(cached, data, size);
    return SameAsView(ToPhysical(cached), data, size) && SameAsView(ToUncached(cached), data, size) &&
           SameAsView(cached, data, size);
}

void NoteMismatch(State& s, const char* kind, uint32_t address, size_t size) {
    if (s.mismatchLines++ < 8) {
        std::fprintf(stderr, "[mods] mod RAM test: MISMATCH %s at 0x%08X (+0x%zX): the windows do not agree\n", kind,
                     address, size);
    }
}

std::string SummaryLocked(const State& s) {
    char text[512];
    uint64_t mismatches = s.textureMismatches;
    for (const Kind& k : s.kinds) mismatches += k.mismatches;
    std::snprintf(text, sizeof(text),
                  "[mods] mod RAM test: staged dvd %llu (0x%llX bytes), arq %llu (0x%llX bytes), ai %llu (0x%llX bytes); "
                  "textures %llu moved (0x%llX bytes, %llu reused, %llu refreshed, %llu skipped); %llu mismatch(es)",
                  static_cast<unsigned long long>(s.kinds[0].count), static_cast<unsigned long long>(s.kinds[0].bytes),
                  static_cast<unsigned long long>(s.kinds[1].count), static_cast<unsigned long long>(s.kinds[1].bytes),
                  static_cast<unsigned long long>(s.kinds[2].count), static_cast<unsigned long long>(s.kinds[2].bytes),
                  static_cast<unsigned long long>(s.texturesMoved), static_cast<unsigned long long>(s.textureBytes),
                  static_cast<unsigned long long>(s.texturesReused),
                  static_cast<unsigned long long>(s.texturesRefreshed),
                  static_cast<unsigned long long>(s.texturesSkipped), static_cast<unsigned long long>(mismatches));
    return text;
}

// Every two seconds while something is staged, so a run that is killed still leaves a recent count in the log.
void MaybeSummary(State& s) {
    const auto now = std::chrono::steady_clock::now();
    if (now - s.lastSummary < std::chrono::seconds(2)) return;
    s.lastSummary = now;
    std::fprintf(stderr, "%s\n", SummaryLocked(s).c_str());
}

// Bytes of a texture of these formats: 32-byte blocks of 8 x 8 texels (CMPR, C4) or 8 x 4 (C8), each level padded to
// whole blocks, levels down to 1 x 1 with mipmaps.
uint32_t TextureBytes(uint32_t width, uint32_t height, uint32_t format, bool mipmap) {
    const uint32_t bw = 8, bh = format == 9 ? 4u : 8u;
    uint64_t total = 0;
    for (uint32_t level = 0; level < 12; ++level) {
        total += uint64_t{(width + bw - 1) / bw} * ((height + bh - 1) / bh) * 32u;
        if (!mipmap || (width == 1 && height == 1)) break;
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
    }
    return total > 0x01000000u ? 0u : static_cast<uint32_t>(total);
}

}  // namespace

bool Enabled() {
    static const bool on = [] {
        const char* value = std::getenv("OPGA_TEST_MODRAM");
        return value != nullptr && value[0] == '1';
    }();
    return on;
}

void TakeStagingBlocks() {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mutex);
    for (Kind& k : s.kinds) {
        if (k.block == 0) k.block = Allocate(k.blockSize, kOwner, std::string("staging for ") + k.name);
    }
    if (s.textureBlock == 0) s.textureBlock = Allocate(State::kTextureBlockSize, kOwner, "texture copies");
    std::fprintf(stderr, "[mods] mod RAM test: on (dvd 0x%08X, arq 0x%08X, ai 0x%08X, textures 0x%08X)\n",
                 s.kinds[0].block, s.kinds[1].block, s.kinds[2].block, s.textureBlock);
}

void StageThrough(const char* kind, uint8_t* bytes, size_t size) {
    if (!Enabled() || bytes == nullptr || size == 0) return;
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mutex);
    Kind* k = nullptr;
    for (Kind& candidate : s.kinds) {
        if (std::strcmp(candidate.name, kind) == 0) k = &candidate;
    }
    if (k == nullptr || k->block == 0) return;
    const bool first = k->count == 0;
    ++k->count;
    k->bytes += size;
    for (size_t done = 0; done < size;) {
        const size_t chunk = std::min<size_t>(size - done, k->blockSize);
        if (!Through(k->block, bytes + done, chunk)) {
            ++k->mismatches;
            NoteMismatch(s, k->name, k->block, chunk);
        }
        // What the copy delivers is what mod RAM gives back, read through the physical window.
        ReadView(ToPhysical(k->block), bytes + done, chunk);
        done += chunk;
    }
    if (first) {
        std::fprintf(stderr, "[mods] mod RAM test: first %s copy (0x%zX bytes) through 0x%08X\n", k->name, size,
                     k->block);
    }
    MaybeSummary(s);
}

uint32_t StageTexture(uint32_t address, uint32_t width, uint32_t height, uint32_t format, bool mipmap) {
    if (!Enabled() || (format != 14 && format != 8 && format != 9) || width == 0 || height == 0) return address;
    const uint32_t physical = CanonicalizeGxMainRamAddress(address);
    if (physical >= Memory::kMem1PhysicalEnd) return address;  // already in mod RAM (or not guest RAM)
    const uint32_t source = Memory::kMem1CachedBase + physical;
    const uint32_t size = TextureBytes(width, height, format, mipmap);
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.textureBlock == 0 || size == 0 || !Memory::Contains(source, size)) {
        ++s.texturesSkipped;
        return address;
    }
    const uint8_t* src = Memory::GetPointer(source, size);
    auto it = s.textures.find(source);
    if (it != s.textures.end() && it->second.size >= size) {
        if (SameAsView(it->second.copy, src, size)) {
            ++s.texturesReused;
        } else {
            if (!Through(it->second.copy, src, size)) {
                ++s.textureMismatches;
                NoteMismatch(s, "texture", it->second.copy, size);
            }
            GxGuestWrite::NotifyWrite(it->second.copy, size);
            ++s.texturesRefreshed;
        }
        MaybeSummary(s);
        return ToPhysical(it->second.copy);
    }
    const uint32_t offset = (s.textureUsed + 31u) & ~31u;
    if (uint64_t{offset} + size > State::kTextureBlockSize) {
        ++s.texturesSkipped;
        return address;
    }
    const uint32_t copy = s.textureBlock + offset;
    s.textureUsed = offset + size;
    if (!Through(copy, src, size)) {
        ++s.textureMismatches;
        NoteMismatch(s, "texture", copy, size);
    }
    GxGuestWrite::NotifyWrite(copy, size);
    s.textures[source] = {copy, size};
    if (s.texturesMoved++ == 0) {
        std::fprintf(stderr,
                     "[mods] mod RAM test: first texture (format %u, %ux%u, 0x%X bytes) moved from 0x%08X to 0x%08X\n",
                     format, width, height, size, source, ToPhysical(copy));
    }
    s.textureBytes += size;
    MaybeSummary(s);
    return ToPhysical(copy);
}

std::string Summary() {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mutex);
    return SummaryLocked(s);
}

}  // namespace mods::modram::test
