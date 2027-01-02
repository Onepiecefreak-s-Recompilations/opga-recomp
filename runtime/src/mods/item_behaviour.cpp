// The item behaviour plan (mods/item_behaviour.h; docs/mod-system-phase9.md step 12): pure, no guest memory.
#include "mods/item_behaviour.h"

#include <cmath>
#include <cstdio>

namespace mods::item_behaviour {

namespace {

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

}  // namespace

const char* CallbackName(uint32_t callback) {
    static const char* const kNames[kCallbacks] = {"init", "exit", "update", "draw"};
    return callback < kCallbacks ? kNames[callback] : "?";
}

const TypeInfo* Plan::Find(uint32_t id) const {
    const auto it = types.find(id);
    return it == types.end() ? nullptr : &it->second;
}

const TypeInfo* Plan::Find(const std::string& stringId) const {
    for (const auto& [id, info] : types) {
        if (info.stringId == stringId) return &info;
    }
    return nullptr;
}

bool Plan::HasData() const {
    for (const auto& [id, info] : types) {
        if (info.touch || info.ai) return true;
    }
    return false;
}

Plan BuildPlan(const items::Plan& items, const statuses::Plan& statuses) {
    Plan plan;
    for (const std::vector<items::Entry>* list : {&items.items, &items.hazards}) {
        for (const items::Entry& e : *list) {
            TypeInfo info;
            info.id = e.id;
            info.stringId = e.stringId;
            info.added = !e.vanilla;
            info.base = e.base >= 0 ? static_cast<uint32_t>(e.base) : e.id;
            if (e.touch.Set()) {
                TouchData t;
                t.heal = e.touch.heal;
                t.gauge = static_cast<int32_t>(e.touch.gauge.value_or(0));
                t.coins = static_cast<int32_t>(e.touch.coins.value_or(0));
                t.support = e.touch.support.value_or(false);
                if (e.touchStatus) {
                    t.status = *e.touchStatus;
                    const statuses::Entry* s = statuses.Find(registry::Kind::Status, *e.touchStatus);
                    t.statusFrames = static_cast<int32_t>(s && s->duration ? *s->duration : 300);
                }
                if (e.touchEffect) {
                    t.itemEffect = *e.touchEffect;
                    const statuses::Entry* s = statuses.Find(registry::Kind::ItemEffect, *e.touchEffect);
                    t.itemEffectFrames = static_cast<int32_t>(s && s->duration ? *s->duration : 900);
                }
                info.touch = t;
            }
            if (e.ai.Set()) {
                AiData a;
                if (e.ai.kind) a.kind = static_cast<uint32_t>(*e.ai.kind);
                a.flags = static_cast<uint32_t>(e.ai.flags.value_or(0));
                info.ai = a;
            }
            plan.types[e.id] = std::move(info);
        }
    }
    return plan;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

int32_t HealAmount(int32_t maxHp, double fraction) {
    const double amount = fraction * static_cast<double>(maxHp);
    return static_cast<int32_t>(std::trunc(amount));
}

std::string Describe(const TouchData& t, int32_t maxHp) {
    std::string text;
    const auto add = [&](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
    if (t.heal) {
        char b[64];
        std::snprintf(b, sizeof(b), "heal %g (%d)", *t.heal, HealAmount(maxHp, *t.heal));
        add(b);
    }
    if (t.gauge) add("gauge " + std::to_string(t.gauge));
    if (t.itemEffect) add("item_effect " + Hex(*t.itemEffect) + " " + std::to_string(t.itemEffectFrames) + " frames");
    if (t.status) add("status " + Hex(*t.status) + " " + std::to_string(t.statusFrames) + " frames");
    if (t.support) add("support");
    if (t.coins) add("coins " + std::to_string(t.coins));
    return text.empty() ? std::string("nothing") : text;
}

}  // namespace mods::item_behaviour
