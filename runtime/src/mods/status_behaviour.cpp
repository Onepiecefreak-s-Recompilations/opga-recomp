// Status behaviour (mods/status_behaviour.h; docs/mod-system-phase9.md step 10): the rules of the live plan and the
// arithmetic, on plain guest memory (the unit test links this file alone). The game side is
// mods/status_behaviour_guest.cpp.
#include "mods/status_behaviour.h"

#include "mods/status_content.h"

#include <algorithm>

namespace mods::status_behaviour {

bool Rules::AnySpeed() const {
    for (const Rule& r : statuses) {
        if (r.speed != 1.0) return true;
    }
    for (const Rule& r : effects) {
        if (r.speed != 1.0) return true;
    }
    return false;
}

const Rule* Rules::Status(uint32_t id) const {
    for (const Rule& r : statuses) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

Rules FromPlan(const statuses::Plan& plan) {
    Rules rules;
    for (const statuses::Entry& e : plan.statuses) {
        if (e.readOnly || !e.visible) continue;
        // A vanilla entry counts only with an edit (its own behaviour is the game's code).
        if (e.vanilla && e.editedBy.empty()) continue;
        Rule r;
        r.id = e.id;
        r.stringId = e.stringId;
        r.speed = e.speed.value_or(1.0);
        r.rotate = e.rotate;
        r.shuffle = e.shuffle;
        r.contact = e.contact;
        r.cleansed = e.cleansed;
        r.water = std::find(e.endsOnWords.begin(), e.endsOnWords.end(), "water") != e.endsOnWords.end();
        r.ai228 = e.aiMirror;
        r.ai22c = e.aiMirror22c;
        if (r.speed == 1.0 && !r.rotate && !r.shuffle && !r.contact && !r.cleansed && !r.water && r.ai228 == 0 && r.ai22c == 0) continue;
        rules.statuses.push_back(std::move(r));
    }
    for (const statuses::Entry& e : plan.effects) {
        if (e.vanilla || !e.speed || *e.speed == 1.0) continue;
        Rule r;
        r.id = e.id;
        r.stringId = e.stringId;
        r.effect = true;
        r.speed = *e.speed;
        rules.effects.push_back(std::move(r));
    }
    rules.live = !rules.statuses.empty() || !rules.effects.empty();
    return rules;
}

bool ContactPasses(uint32_t result, uint32_t attackClass) {
    const bool reaches = result == 0 || result == 1 || result == 5 || result == 6;
    return reaches && (attackClass == 9 || attackClass == 10);
}

bool EndsInWater(bool hasWater, float y, float waterHeight) { return hasWater && y <= waterHeight; }

std::vector<uint32_t> CleanseIds(const Rules& rules) {
    std::vector<uint32_t> ids(std::begin(kCleansedVanilla), std::end(kCleansedVanilla));
    for (const Rule& r : rules.statuses) {
        if (r.cleansed && std::find(ids.begin(), ids.end(), r.id) == ids.end()) ids.push_back(r.id);
    }
    return ids;
}

float AngleOf(uint32_t n) {
    static constexpr float kAngles[3] = {-1.5707964f, 1.5707964f, 3.1415927f};  // 0xBFC90FDB, 0x3FC90FDB, 0x40490FDB
    return kAngles[n % 3];
}

std::vector<uint32_t> ShuffleButtons(const std::vector<uint32_t>& picks) {
    std::vector<uint32_t> table(std::begin(kFaceButtons), std::end(kFaceButtons));
    for (size_t i = 0; i + 1 < picks.size() && i < 16; i += 2) std::swap(table[picks[i] & 3], table[picks[i + 1] & 3]);
    if (table[0] == kFaceButtons[0] && table[1] == kFaceButtons[1] && table[2] == kFaceButtons[2]) {
        table.assign(std::begin(kFixedButtons), std::end(kFixedButtons));
    }
    return table;
}

namespace {
uint32_t Read32(tables::GuestMemory& memory, uint32_t at) {
    uint8_t b[4] = {};
    memory.Read(at, b, 4);
    return static_cast<uint32_t>(b[0]) << 24 | static_cast<uint32_t>(b[1]) << 16 | static_cast<uint32_t>(b[2]) << 8 | b[3];
}
void Write32(tables::GuestMemory& memory, uint32_t at, uint32_t v) {
    const uint8_t b[4] = {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
    memory.Write(at, b, 4);
}
}  // namespace

Added MirrorAfter(tables::GuestMemory& memory, uint32_t fighter, uint32_t bits228, uint32_t bits22c) {
    Added added;
    if (bits228 != 0) {
        const uint32_t word = Read32(memory, fighter + kMirror228);
        added.w228 = bits228 & ~word;
        Write32(memory, fighter + kMirror228, word | bits228);
    }
    if (bits22c != 0) {
        const uint32_t word = Read32(memory, fighter + kMirror22C);
        added.w22c = bits22c & ~word;
        Write32(memory, fighter + kMirror22C, word | bits22c);
    }
    return added;
}

void MirrorBefore(tables::GuestMemory& memory, uint32_t fighter, const Added& added) {
    if (added.w228 != 0) Write32(memory, fighter + kMirror228, Read32(memory, fighter + kMirror228) & ~added.w228);
    if (added.w22c != 0) Write32(memory, fighter + kMirror22C, Read32(memory, fighter + kMirror22C) & ~added.w22c);
}

}  // namespace mods::status_behaviour
