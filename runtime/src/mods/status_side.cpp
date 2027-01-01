// The status side block's rules and slot arithmetic (mods/status_side.h; docs/mod-system-phase9.md L2 and step 4), over
// any guest memory (the unit test opga_status_tests runs it on a buffer). The wraps, mod RAM and guest calls are in
// mods/status_side_guest.cpp.
#include "mods/status_side.h"

#include "mods/status_content.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace mods::status_side {

const Rule* Rules::Find(uint32_t id) const {
    const auto it = byId.find(id);
    return it == byId.end() ? nullptr : &it->second;
}

std::optional<HitAnswer> GameCase(uint32_t hitType) {
    // CharaDamage::ApplyStatusEffect's cases (jump table 0x80327058, tables: vanilla): li r31 status, li r30 frames,
    // li r29 scaled; registries/status.toml holds the same rows (checked by opga_registry_tests).
    struct Case {
        uint32_t hit;
        HitAnswer answer;
    };
    static constexpr Case kCases[] = {
        {0x01, {0x00, 300, true}},  {0x02, {0x01, 600, true}},  {0x03, {0x02, 300, true}},  {0x06, {0x04, 900, true}},
        {0x07, {0x05, 500, true}},  {0x08, {0x06, 600, true}},  {0x09, {0x07, 300, true}},  {0x0A, {0x09, 0, true}},
        {0x0C, {0x0C, 180, false}}, {0x0D, {0x0D, 120, false}}, {0x0E, {0x0E, 600, true}},  {0x0F, {0x0F, 600, true}},
        {0x10, {0x10, 600, true}},  {0x11, {0x11, 60, false}},  {0x12, {0x12, 0, false}},
    };
    for (const Case& c : kCases) {
        if (c.hit == hitType) return c.answer;
    }
    return std::nullopt;
}

HitAnswer Rules::FromHit(uint32_t hitType) const {
    const auto added = hitTypes.find(hitType);
    if (added != hitTypes.end()) {
        const Rule* rule = Find(added->second);
        if (rule != nullptr) return {static_cast<int32_t>(rule->id), rule->duration, rule->scaledByStat};
    }
    std::optional<HitAnswer> game = GameCase(hitType);
    if (!game) return {};
    if (const Rule* rule = Find(static_cast<uint32_t>(game->status))) {
        if (rule->editDuration) game->frames = rule->duration;
        if (rule->editScaled) game->scaled = rule->scaledByStat;
    }
    return *game;
}

int Rules::SlotOf(uint32_t id) const {
    for (size_t i = 0; i < side.size(); ++i) {
        if (side[i] == id) return static_cast<int>(i);
    }
    return -1;
}

Rules FromPlan(const statuses::Plan& plan) {
    Rules rules;
    for (const statuses::Entry& e : plan.statuses) {
        if (e.readOnly) continue;                                          // dizzy, invincible: no slot
        if (e.vanilla ? e.id >= kVanillaCount : e.id < 0x20 || e.id > 0xFF) continue;
        Rule r;
        r.id = e.id;
        r.stringId = e.stringId;
        r.vanilla = e.vanilla;
        r.visible = e.visible;
        r.duration = e.duration.value_or(0);
        r.scaledByStat = e.scaledByStat;
        if (e.tick.percent) {
            r.tick = true;
            r.percent = *e.tick.percent;
            r.interval = e.tick.interval.value_or(kDefaultInterval);
            r.canKo = e.tick.canKo.value_or(false);
        }
        r.hitType = e.hitType;
        r.blocks = e.blocks;
        r.endsOn = e.endsOn;
        r.group = e.group;
        if (e.vanilla) {
            const auto gave = [&e](const char* key) { return std::find(e.given.begin(), e.given.end(), key) != e.given.end(); };
            const bool groupEdited = gave("group");
            if (!e.visible || !e.blocks.empty() || !e.endsOn.empty() || groupEdited) rules.live = true;
            // Step 7 (L4): an edited duration / scaled_by_stat / tick of a vanilla status takes effect.
            r.editDuration = gave("duration") && e.duration.has_value();
            r.editScaled = gave("scaled_by_stat");
            r.editTick = gave("tick") && r.tick;
            if (r.editDuration || r.editScaled || r.editTick) rules.live = true;
            if (r.editTick) rules.dataTicks.push_back(e.id);
        } else {
            rules.side.push_back(e.id);
            rules.live = true;
            if (e.visible && e.hitType) rules.hitTypes[*e.hitType] = e.id;
        }
        rules.byId.emplace(e.id, std::move(r));
    }
    return rules;
}

int16_t TickDelta(double percent, int16_t maxHp) {
    const float product = static_cast<float>(percent) * static_cast<float>(maxHp);
    const int32_t truncated = static_cast<int16_t>(static_cast<int32_t>(product));  // fctiwz, extsh
    return static_cast<int16_t>(-(truncated / 100));
}

int16_t DataTick(const Rule& rule, int16_t elapsed, int16_t maxHp) {
    if (!rule.tick || rule.interval <= 0 || elapsed % rule.interval != 0) return 0;
    return TickDelta(rule.percent, maxHp);
}

namespace {
uint16_t ReadHalf(const tables::GuestMemory& memory, uint32_t at) {
    uint8_t b[2] = {};
    if (!memory.Read(at, b, 2)) return 0;
    return static_cast<uint16_t>((b[0] << 8) | b[1]);
}
void WriteHalf(tables::GuestMemory& memory, uint32_t at, uint16_t v) {
    const uint8_t b[2] = {static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
    memory.Write(at, b, 2);
}
}  // namespace

Hidden Hide(tables::GuestMemory& memory, uint32_t cp, const std::vector<uint32_t>& ids) {
    Hidden hidden;
    for (const uint32_t id : ids) {
        if (id >= kVanillaCount) continue;
        const uint32_t at = cp + kSlots + kSlotBytes * id;
        const int16_t word = static_cast<int16_t>(ReadHalf(memory, at));
        if (word == 0) continue;
        hidden.emplace_back(id, word);
        WriteHalf(memory, at, 0);
    }
    return hidden;
}

void Restore(tables::GuestMemory& memory, uint32_t cp, const Hidden& hidden) {
    for (const auto& [id, word] : hidden) WriteHalf(memory, cp + kSlots + kSlotBytes * id, static_cast<uint16_t>(word));
}

Hidden Isolate(tables::GuestMemory& memory, uint32_t cp, uint32_t id, uint32_t flags) {
    std::vector<uint32_t> others;
    for (uint32_t i = 0; i < kVanillaCount; ++i) {
        if (i != id) others.push_back(i);
    }
    Hidden hidden = Hide(memory, cp, others);
    const uint32_t elapsedAt = cp + kSlots + kSlotBytes * id + 4;
    WriteHalf(memory, elapsedAt, static_cast<uint16_t>(static_cast<int16_t>(ReadHalf(memory, elapsedAt)) - 1));
    uint8_t w[4] = {};
    if (memory.Read(cp + kFrameFlags, w, 4)) {
        uint32_t now = (uint32_t(w[0]) << 24) | (uint32_t(w[1]) << 16) | (uint32_t(w[2]) << 8) | w[3];
        now |= flags & kFrameFlagsCleared;
        const uint8_t o[4] = {static_cast<uint8_t>(now >> 24), static_cast<uint8_t>(now >> 16), static_cast<uint8_t>(now >> 8),
                              static_cast<uint8_t>(now)};
        memory.Write(cp + kFrameFlags, o, 4);
    }
    return hidden;
}

int16_t ScaledFrames(int64_t frames, float factor) {
    const float product = static_cast<float>(frames) * factor;
    if (!std::isfinite(product)) return 0;
    return static_cast<int16_t>(static_cast<int32_t>(product));
}

uint16_t Block::Read16(uint32_t at) const {
    uint8_t b[2] = {};
    if (!memory_.Read(at, b, 2)) return 0;
    return static_cast<uint16_t>((b[0] << 8) | b[1]);
}
uint8_t Block::Read8(uint32_t at) const {
    uint8_t b = 0;
    memory_.Read(at, &b, 1);
    return b;
}
void Block::Write16(uint32_t at, uint16_t v) {
    const uint8_t b[2] = {static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
    memory_.Write(at, b, 2);
}
void Block::Write8(uint32_t at, uint8_t v) { memory_.Write(at, &v, 1); }

Slot Block::Side(int slot) const {
    Slot s;
    if (block_ == 0 || slot < 0) return s;
    const uint32_t at = block_ + kSlotBytes * static_cast<uint32_t>(slot);
    s.active = static_cast<int16_t>(Read16(at));
    s.duration = static_cast<int16_t>(Read16(at + 2));
    s.elapsed = static_cast<int16_t>(Read16(at + 4));
    s.order = Read8(at + 6);
    return s;
}

void Block::WriteSide(int slot, const Slot& s) {
    if (block_ == 0 || slot < 0) return;
    const uint32_t at = block_ + kSlotBytes * static_cast<uint32_t>(slot);
    Write16(at, static_cast<uint16_t>(s.active));
    Write16(at + 2, static_cast<uint16_t>(s.duration));
    Write16(at + 4, static_cast<uint16_t>(s.elapsed));
    Write8(at + 6, s.order);
    Write8(at + 7, 0);
}

bool Block::VanillaActive(uint32_t id) const {
    return id < kVanillaCount && Read16(cp_ + kSlots + kSlotBytes * id) != 0;
}
Slot Block::Vanilla(uint32_t id) const {
    Slot s;
    if (id >= kVanillaCount) return s;
    const uint32_t at = cp_ + kSlots + kSlotBytes * id;
    s.active = static_cast<int16_t>(Read16(at));
    s.duration = static_cast<int16_t>(Read16(at + 2));
    s.elapsed = static_cast<int16_t>(Read16(at + 4));
    s.order = Read8(cp_ + kOrderBytes + id);
    return s;
}

void Block::WriteVanilla(uint32_t id, const Slot& s) {
    if (id >= kVanillaCount) return;
    const uint32_t at = cp_ + kSlots + kSlotBytes * id;
    Write16(at, static_cast<uint16_t>(s.active));
    Write16(at + 2, static_cast<uint16_t>(s.duration));
    Write16(at + 4, static_cast<uint16_t>(s.elapsed));
}

uint8_t Block::VanillaOrder(uint32_t id) const { return id < kVanillaCount ? Read8(cp_ + kOrderBytes + id) : 0; }

bool Block::Active(uint32_t id) const {
    if (id < kVanillaCount) return VanillaActive(id);
    return Side(rules_.SlotOf(id)).active != 0;
}

uint8_t Block::Order(uint32_t id) const {
    if (!Active(id)) return 0;
    return id < kVanillaCount ? VanillaOrder(id) : Side(rules_.SlotOf(id)).order;
}

void Block::SetOrder(uint32_t id, uint8_t order) {
    if (id < kVanillaCount) {
        Write8(cp_ + kOrderBytes + id, order);
        return;
    }
    const int slot = rules_.SlotOf(id);
    Slot s = Side(slot);
    s.order = order;
    WriteSide(slot, s);
}

void Block::End(uint32_t id) {
    if (id < kVanillaCount) {
        Write16(cp_ + kSlots + kSlotBytes * id, 0);  // as CharaStatus::Clear 800921E8: the active halfword only
        return;
    }
    const int slot = rules_.SlotOf(id);
    Slot s = Side(slot);
    s.active = 0;
    WriteSide(slot, s);
}

std::optional<std::string> Block::Refusal(uint32_t id) const {
    const Rule* rule = rules_.Find(id);
    if (rule == nullptr) return std::nullopt;
    if (!rule->visible) return std::string("hidden");
    for (const auto& [otherId, other] : rules_.byId) {
        if (otherId == id || other.blocks.empty() || !Active(otherId)) continue;
        if (std::find(other.blocks.begin(), other.blocks.end(), id) != other.blocks.end()) {
            return "blocked by " + other.stringId;
        }
    }
    return std::nullopt;
}

std::vector<uint32_t> Block::ClearGroup(uint32_t id) {
    std::vector<uint32_t> cleared;
    const Rule* rule = rules_.Find(id);
    if (rule == nullptr || rule->group.empty()) return cleared;
    for (const auto& [otherId, other] : rules_.byId) {
        if (otherId == id || other.group != rule->group || !Active(otherId)) continue;
        End(otherId);
        cleared.push_back(otherId);
    }
    return cleared;
}

bool Block::AnySideActive() const {
    for (size_t i = 0; i < rules_.side.size(); ++i) {
        if (Side(static_cast<int>(i)).active != 0) return true;
    }
    return false;
}

uint32_t Block::MaxOrder(bool sideOnly) const {
    uint32_t max = sideOnly ? 0 : kOrderFloor;
    if (!sideOnly) {
        for (uint32_t i = 0; i < kVanillaCount; ++i) {
            if (VanillaActive(i)) max = std::max<uint32_t>(max, VanillaOrder(i));
        }
    }
    for (size_t i = 0; i < rules_.side.size(); ++i) {
        const Slot s = Side(static_cast<int>(i));
        if (s.active != 0) max = std::max<uint32_t>(max, s.order);
    }
    return max;
}

void Block::Renumber() {
    // (order, array, id): vanilla (0) before side (1) on a tie.
    std::vector<std::tuple<uint32_t, int, uint32_t>> active;
    for (uint32_t i = 0; i < kVanillaCount; ++i) {
        if (VanillaActive(i)) active.emplace_back(VanillaOrder(i), 0, i);
    }
    for (const uint32_t id : rules_.side) {
        const Slot s = Side(rules_.SlotOf(id));
        if (s.active != 0) active.emplace_back(s.order, 1, id);
    }
    std::sort(active.begin(), active.end());
    uint32_t next = kOrderFloor + 1;
    for (const auto& [order, array, id] : active) SetOrder(id, static_cast<uint8_t>(next++));
}

void Block::SetSide(uint32_t id, int16_t frames) {
    const int slot = rules_.SlotOf(id);
    if (slot < 0 || block_ == 0) return;
    Slot s = Side(slot);
    s.active = 1;
    s.duration = frames;
    s.elapsed = 0;
    WriteSide(slot, s);
    // The base's loop: inactive orders zeroed, then 1 + the max over the active slots (this one included).
    for (size_t i = 0; i < rules_.side.size(); ++i) {
        Slot other = Side(static_cast<int>(i));
        if (other.active == 0 && other.order != 0) {
            other.order = 0;
            WriteSide(static_cast<int>(i), other);
        }
    }
    const uint32_t order = MaxOrder(false) + 1;
    s = Side(slot);
    s.order = static_cast<uint8_t>(std::min<uint32_t>(order, 0xFF));
    WriteSide(slot, s);
    if (order > kOrderLimit) Renumber();
}

void Block::ClearSide(uint32_t id) {
    const int slot = rules_.SlotOf(id);
    if (slot < 0) return;
    Slot s = Side(slot);
    s.active = 0;  // as the base Clear: duration, elapsed and order stay
    WriteSide(slot, s);
}

void Block::AfterVanillaSet(uint32_t id) {
    if (id >= kVanillaCount || !VanillaActive(id) || !AnySideActive()) return;
    const uint32_t wanted = MaxOrder(true) + 1;
    const uint32_t byte = VanillaOrder(id);
    if (wanted <= byte) return;
    SetOrder(id, static_cast<uint8_t>(std::min<uint32_t>(wanted, 0xFF)));
    if (wanted > kOrderLimit) Renumber();
}

std::vector<uint32_t> Block::EndsOn(uint32_t id) {
    std::vector<uint32_t> ended;
    if (!Active(id)) return ended;
    for (const auto& [otherId, other] : rules_.byId) {
        if (otherId == id || other.endsOn.empty() || !Active(otherId)) continue;
        if (std::find(other.endsOn.begin(), other.endsOn.end(), id) == other.endsOn.end()) continue;
        End(otherId);
        ended.push_back(otherId);
    }
    return ended;
}

std::vector<uint32_t> Block::Reset() {
    std::vector<uint32_t> active;
    for (size_t i = 0; i < rules_.side.size(); ++i) {
        if (Side(static_cast<int>(i)).active != 0) active.push_back(rules_.side[i]);
        WriteSide(static_cast<int>(i), Slot{});
    }
    return active;
}

Block::TickResult Block::Tick() {
    TickResult result;
    const int16_t maxHp = static_cast<int16_t>(Read16(cp_ + kMaxHp));
    for (size_t i = 0; i < rules_.side.size(); ++i) {
        Slot s = Side(static_cast<int>(i));
        if (s.active == 0) continue;
        const Rule* rule = rules_.Find(rules_.side[i]);
        // The base's loop (800922FC-80092330): elapsed + 1 first, then the end when a positive duration is passed (the
        // case body is skipped that frame), else the case; a tick on elapsed % interval == 0.
        s.elapsed = static_cast<int16_t>(s.elapsed + 1);
        if (s.duration > 0 && s.elapsed > s.duration) {
            s.active = 0;
            WriteSide(static_cast<int>(i), s);
            result.ended.push_back(rules_.side[i]);
            continue;
        }
        WriteSide(static_cast<int>(i), s);
        result.running.push_back(rules_.side[i]);
        if (rule == nullptr) continue;
        const int16_t delta = DataTick(*rule, s.elapsed, maxHp);
        if (delta == 0) continue;
        result.damage.push_back({rule->id, delta, rule->canKo ? 0u : 2u});
    }
    return result;
}

}  // namespace mods::status_side
