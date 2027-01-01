// Group costume (mods/points/costume.h; docs/mod-system-phase6.md step 3): costume.list, costume.owned and
// costume.label over the live costume plan (mods/costumes.h), their script bindings and the action costume.unlock. No
// site: the guest backend of the defaults is costume_guest.cpp.
#include "mods/points/costume.h"

#include "mods/save_store.h"
#include "mods/script_bindings.h"

#include <cstdio>

namespace mods::points::costume {

CostumeList list("costume.list");
FilterPoint<CostumeCtx, bool> owned("costume.owned");
ProviderPoint<std::string, CostumeCtx, std::string> label("costume.label");
FilterPoint<CostumeCtx, std::string> logic("costume.logic");

namespace {

costumes::Backend& Backend() {
    static costumes::Backend backend;
    return backend;
}

CostumeCtx CtxOf(const costumes::Costume& costume) {
    return CostumeCtx{static_cast<int32_t>(costume.fighter), costume.fighterId, costume.stringId,
                      static_cast<int32_t>(costume.index)};
}

}  // namespace

void SetBackend(costumes::Backend backend) { Backend() = std::move(backend); }
const costumes::Backend& CurrentBackend() { return Backend(); }

std::vector<const costumes::Costume*> List(uint32_t fighter) {
    const costumes::Plan& plan = costumes::Live();
    std::vector<const costumes::Costume*> planned = plan.List(fighter);
    const costumes::Fighter* f = plan.FighterOf(fighter);
    if (f == nullptr || list.SubscriberCount() == 0) return planned;
    std::vector<CostumeList::Item> items;
    for (const costumes::Costume* c : planned) items.push_back({c->stringId, c->index});
    ListCtx ctx{static_cast<int32_t>(fighter), f->stringId};
    list.Apply(ctx, items);
    std::vector<const costumes::Costume*> out;
    for (const CostumeList::Item& item : items) {
        const costumes::Costume* c = plan.Find(item.id);
        if (c == nullptr || c->fighter != fighter) {
            HookHub::Note("list costume.list: '" + item.id + "' is no costume of " + f->stringId + " (dropped)");
            continue;
        }
        out.push_back(c);
    }
    return out;
}

bool Owned(const costumes::Costume& costume) {
    const bool value = costumes::DefaultOwned(costume, Backend());
    if (owned.SubscriberCount() == 0) return value;
    CostumeCtx ctx = CtxOf(costume);
    return owned.Apply(ctx, value);
}

std::string Label(const costumes::Costume& costume) {
    CostumeCtx ctx = CtxOf(costume);
    return label.Call(costume.stringId, ctx, [&costume](CostumeCtx&) { return costumes::DefaultLabel(costume); });
}

costumes::UnlockResult Unlock(const costumes::Costume& costume) {
    const costumes::UnlockResult result = costumes::Unlock(costume, Backend());
    std::fprintf(stderr, "[mods] costume.unlock %s (%s 0x%02X index %u): %s%s\n", costume.stringId.c_str(),
                 costume.fighterId.c_str(), costume.fighter, costume.index, result.where.c_str(),
                 result.done ? (result.newly ? ", now owned" : ", owned already") : (": not done: " + result.why).c_str());
    std::fflush(stderr);
    return result;
}

const costumes::Costume* Logic(const costumes::Costume& costume) {
    const costumes::Plan& plan = costumes::Live();
    const costumes::Costume* fallback = costume.base.empty() ? &costume : plan.Find(costume.base);
    if (fallback == nullptr) fallback = &costume;
    if (logic.SubscriberCount() == 0) return fallback;
    CostumeCtx ctx = CtxOf(costume);
    const std::string answer = logic.Apply(ctx, fallback->stringId);
    if (answer == fallback->stringId) return fallback;
    const costumes::Costume* chosen = plan.Find(answer);
    const costumes::Fighter* f = plan.FighterOf(costume.fighter);
    const bool ofFighter = chosen != nullptr && (chosen->fighter == costume.fighter ||
                                                 (f != nullptr && f->base >= 0 && chosen->fighter == static_cast<uint32_t>(f->base)));
    if (!ofFighter) {
        HookHub::Note("filter costume.logic: '" + answer + "' is no costume of " + costume.fighterId + " or its base (" +
                      costume.stringId + " keeps " + fallback->stringId + ")");
        return fallback;
    }
    return chosen;
}

std::string ProvidersOf(const std::string& stringId) {
    if (!HookHub::Frozen() || !label.Provided(stringId)) return {};
    return std::string(label.Name()) + " (" + HookHub::Owner(label.Holder(stringId)).id + ")";
}

}  // namespace mods::points::costume

void mods::points::BindCostume() {
    namespace b = ::mods::scripts::bindings;
    using namespace costume;
    // list:add("<costume id>") (any value): the adapter resolves every item by its string id.
    const std::function<std::optional<uint32_t>(const b::Value&, std::string*)> adder =
        [](const b::Value&, std::string*) -> std::optional<uint32_t> { return 0xFFFFFFFFu; };
    b::Register(b::List(list, {b::ReadOnly("fighter", &ListCtx::fighter), b::ReadOnly("character", &ListCtx::character)},
                        adder));
    const std::vector<b::Field> fields = {b::ReadOnly("fighter", &CostumeCtx::fighter),
                                          b::ReadOnly("character", &CostumeCtx::character),
                                          b::ReadOnly("costume", &CostumeCtx::costume),
                                          b::ReadOnly("index", &CostumeCtx::index)};
    b::Register(b::Filter(owned, fields));
    b::Register(b::Provider(label, fields));
    b::Register(b::Filter(logic, fields));  // step 4
}
