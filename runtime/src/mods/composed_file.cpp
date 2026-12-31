// A composed disc file: a range map over vanilla, mod, cache and memory sources (runtime/include/mods/composed_file.h).
#include "mods/composed_file.h"

#include "hle/dvd_contract.h"

#include <algorithm>
#include <cstring>

namespace mods {
namespace {

std::string ComposedSourceText(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

}  // namespace

const char* RangeSourceName(RangeSource source) {
    switch (source) {
    case RangeSource::Vanilla: return "vanilla";
    case RangeSource::Mod: return "mod";
    case RangeSource::Cache: return "cache";
    case RangeSource::Memory: return "memory";
    }
    return "?";
}

bool ComposedFile::Finalize(std::string* error) {
    const auto fail = [&](std::string text) {
        if (error) *error = name + ": " + text;
        return false;
    };
    ranges.erase(std::remove_if(ranges.begin(), ranges.end(), [](const ComposedRange& r) { return r.length == 0; }),
                 ranges.end());
    std::stable_sort(ranges.begin(), ranges.end(),
                     [](const ComposedRange& a, const ComposedRange& b) { return a.offset < b.offset; });
    for (size_t i = 0; i < ranges.size(); ++i) {
        const ComposedRange& r = ranges[i];
        if (r.offset + r.length > size) return fail("range at " + std::to_string(r.offset) + " runs past the size");
        if (i > 0 && ranges[i - 1].offset + ranges[i - 1].length > r.offset) {
            return fail("ranges overlap at " + std::to_string(r.offset));
        }
        if (r.source == RangeSource::Memory) {
            if (r.file >= blobs.size() || !blobs[r.file] || r.sourceOffset + r.length > blobs[r.file]->size()) {
                return fail("memory range at " + std::to_string(r.offset) + " has no buffer");
            }
        } else if (r.file >= files.size()) {
            return fail("range at " + std::to_string(r.offset) + " names no file");
        }
        if (r.mod >= 0 && static_cast<size_t>(r.mod) >= mods.size()) {
            return fail("range at " + std::to_string(r.offset) + " names no mod");
        }
    }
    logged_ = std::make_unique<std::atomic<bool>[]>(ranges.size());
    return true;
}

const ComposedRange* ComposedFile::RangeAt(uint64_t offset) const {
    auto it = std::upper_bound(ranges.begin(), ranges.end(), offset,
                               [](uint64_t value, const ComposedRange& r) { return value < r.offset; });
    if (it == ranges.begin()) return nullptr;
    --it;
    return offset < it->offset + it->length ? &*it : nullptr;
}

bool ComposedFile::Read(uint64_t offset, uint32_t length, uint8_t* out, ComposedReadError& error) const {
    const uint64_t end = offset + length;
    std::memset(out, 0, length);
    auto it = std::upper_bound(ranges.begin(), ranges.end(), offset,
                               [](uint64_t value, const ComposedRange& r) { return value < r.offset; });
    if (it != ranges.begin()) --it;
    for (; it != ranges.end() && it->offset < end; ++it) {
        const uint64_t from = std::max(offset, it->offset);
        const uint64_t to = std::min(end, it->offset + it->length);
        if (from >= to) continue;
        const uint64_t at = it->sourceOffset + (from - it->offset);
        const uint32_t take = static_cast<uint32_t>(to - from);
        uint8_t* dest = out + (from - offset);
        if (it->source == RangeSource::Memory) {
            std::memcpy(dest, blobs[it->file]->data() + at, take);
            continue;
        }
        std::vector<uint8_t> piece;
        DvdReadContract::HostReadFailure failure;
        if (!DvdReadContract::ReadExact(files[it->file], at, take, piece, failure)) {
            error = {ComposedSourceText(files[it->file]), at, take, DvdReadContract::Describe(failure)};
            return false;
        }
        std::memcpy(dest, piece.data(), take);
    }
    return true;
}

const ComposedRange* ComposedFile::TakeFirstModRead(uint64_t offset) const {
    const ComposedRange* range = RangeAt(offset);
    if (!range || range->mod < 0 || !logged_) return nullptr;
    const size_t index = static_cast<size_t>(range - ranges.data());
    if (logged_[index].exchange(true, std::memory_order_relaxed)) return nullptr;
    return range;
}

uint64_t ComposedFile::ModBytes() const {
    uint64_t total = 0;
    for (const ComposedRange& r : ranges) {
        if (r.mod >= 0) total += r.length;
    }
    return total;
}

}  // namespace mods
