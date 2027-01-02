// The look of statuses and item effects (runtime/include/mods/status_look.h; docs/mod-system-phase9.md step 13) without
// the game: the tint priority against the game's modes (ranks, order ties, among looks), the flicker colours, the model
// parts (the frozen shell's list without the character's parts), the mod models' common numbers (shared files, the
// sixth refused) and their battle/battle.pac rows, and the rules of a plan.
#include "mods/status_look.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

using namespace mods;
using namespace mods::status_look;

statuses::LookTint Tint(int priority, uint8_t r = 10, uint8_t g = 20, uint8_t b = 30) {
    statuses::LookTint t;
    t.colour[0] = r;
    t.colour[1] = g;
    t.colour[2] = b;
    t.priority = priority;
    return t;
}

statuses::Entry Added(registry::Kind kind, uint32_t id, const std::string& sid, const std::string& mod) {
    statuses::Entry e;
    e.kind = kind;
    e.id = id;
    e.stringId = sid;
    e.mod = mod;
    e.vanilla = false;
    e.lookMod = mod;
    e.soundMod = mod;
    e.lookFolder = std::filesystem::path("C:/mods") / mod;
    e.file = "content/statuses/look.toml";
    return e;
}

void Ranks() {
    Check(RankOfMode(0) == 0 && RankOfMode(8) == 0 && RankOfMode(0xFF) == 0, "modes 0, 8 and 0xFF have rank 0");
    Check(RankOfMode(1) == 4 && RankOfMode(2) == 3 && RankOfMode(3) == 2 && RankOfMode(4) == 2, "modes 1-4 ranks 4, 3, 2, 2");
    Check(RankOfMode(5) == 1 && RankOfMode(6) == 1 && RankOfMode(7) == 1, "modes 5-7 rank 1");
}

// The mode written when a look's tint ends: a status mode the game did not pick and whose status is off, never 3 / 4;
// and the frame counts UpdateTint gives FadeFighterTint (defined for every mode after a written 5-7).
void Resend() {
    Check(ResendMode(0, false, false, false) == 7, "mode 0: 7 written");
    Check(ResendMode(7, false, false, false) == 6, "mode 7: 6 written");
    Check(ResendMode(0, true, false, false) == 6, "status 1 / 6 on: 6 written");
    Check(ResendMode(0, true, true, false) == 5, "statuses 1 and 2 on: 5 written");
    Check(ResendMode(6, true, true, true) == 7 && ResendMode(7, true, true, true) == 6, "all on: the first that is not the game's mode");
    for (int m = 0; m <= 8; ++m) {
        const uint8_t w = ResendMode(static_cast<uint8_t>(m), m == 7, m == 6, m == 5);
        Check(w != m && w >= 5 && w <= 7, "the written mode is 5-7 and not the game's mode " + std::to_string(m));
        for (int next = 0; next <= 7; ++next) {
            if (next == w) continue;
            Check(GameFade(w, static_cast<uint8_t>(next)).has_value(), "a defined fade from written mode " + std::to_string(w) + " to " + std::to_string(next));
        }
    }
    Check(GameFade(7, 0) == std::optional<int32_t>(30) && GameFade(5, 0) == std::optional<int32_t>(30), "30 back to the stage light after 5-7");
    Check(GameFade(1, 0) == std::optional<int32_t>(0) && GameFade(8, 0) == std::optional<int32_t>(0), "0 to the stage light after 1 and 8");
    Check(!GameFade(0xFF, 0).has_value(), "after 0xFF the stage light's count is the leftover r29");
    Check(GameFade(7, 1) == std::optional<int32_t>(0) && GameFade(7, 3) == std::optional<int32_t>(0) && GameFade(7, 6) == std::optional<int32_t>(30), "modes 1 and 3 fade 0, 6 fades 30");
}

void Pick() {
    const std::vector<TintCandidate> order{{0, Tint(1), 3, 0x20, false}};
    Check(PickTint(order, 0, 0) == std::optional<size_t>(0), "an order tint wins over mode 0");
    Check(PickTint(order, 7, 2) == std::optional<size_t>(0), "an order tint newer than poison wins over mode 7");
    Check(!PickTint(order, 7, 5).has_value(), "an order tint older than poison loses to mode 7");
    Check(!PickTint(order, 7, 3).has_value(), "an order tie keeps the game's mode 7");
    Check(!PickTint(order, 3, 0).has_value(), "an order tint loses to the burning flicker");
    Check(!PickTint(order, 1, 0).has_value(), "an order tint loses to the hit flash");
    const std::vector<TintCandidate> none{{0, Tint(0), 9, 0x20, false}};
    Check(PickTint(none, 0, 0) == std::optional<size_t>(0), "a none tint shows while the game has none");
    Check(!PickTint(none, 5, 0).has_value(), "a none tint loses to oil");
    const std::vector<TintCandidate> burning{{0, Tint(2), 0, 0x20, false}};
    Check(!PickTint(burning, 4, 0).has_value(), "a burning tint ties mode 4 and keeps the game's");
    Check(PickTint(burning, 6, 9) == std::optional<size_t>(0), "a burning tint wins over rotation (rank 1) whatever the order");
    const std::vector<TintCandidate> flash{{0, Tint(4), 0, 0x20, false}};
    Check(PickTint(flash, 2, 0) == std::optional<size_t>(0), "a flash tint wins over the burst");
    Check(!PickTint(flash, 1, 0).has_value(), "a flash tint ties the hit flash and keeps the game's");
    // Among looks: priority, then order, then a status before an item effect, then the lower id.
    const std::vector<TintCandidate> many{{0, Tint(1), 4, 0x20, false}, {1, Tint(2), 2, 0x21, false}, {2, Tint(1), 9, 0x22, false}};
    Check(PickTint(many, 0, 0) == std::optional<size_t>(1), "the higher priority wins among looks");
    const std::vector<TintCandidate> newer{{0, Tint(1), 4, 0x20, false}, {1, Tint(1), 6, 0x21, false}};
    Check(PickTint(newer, 0, 0) == std::optional<size_t>(1), "the newer order wins among equal priorities");
    const std::vector<TintCandidate> effect{{0, Tint(1), 0, 0x10, true}, {1, Tint(1), 0, 0x30, false}};
    Check(PickTint(effect, 0, 0) == std::optional<size_t>(1), "a status before an item effect at the same priority and order");
    const std::vector<TintCandidate> ids{{0, Tint(1), 0, 0x12, true}, {1, Tint(1), 0, 0x11, true}};
    Check(PickTint(ids, 0, 0) == std::optional<size_t>(1), "the lower id last");
    Check(!PickTint({}, 0, 0).has_value(), "no candidate, no tint");
}

void Flicker() {
    statuses::LookTint t = Tint(1, 1, 2, 3);
    uint8_t c[3];
    TintColour(t, 5, c);
    Check(c[0] == 1 && c[1] == 2 && c[2] == 3, "no flicker: the colour");
    t.flicker = true;
    t.flickerColour[0] = 200;
    t.flickerColour[1] = 201;
    t.flickerColour[2] = 202;
    t.flickerFrames = 2;
    const int expect[] = {0, 0, 1, 1, 0, 0, 1};
    for (uint32_t f = 0; f < 7; ++f) {
        TintColour(t, f, c);
        Check((c[0] == 200) == (expect[f] == 1), "flicker every 2 frames at frame " + std::to_string(f));
    }
}

void Parts() {
    statuses::Look l;
    Check(ModelParts(l) == std::vector<uint32_t>{0x11}, "a model without parts goes on part 0x11");
    l.modelParts = {0x10, 0x12};
    Check(ModelParts(l) == std::vector<uint32_t>({0x10, 0x12}), "model_parts as given");
    l.frozenParts = true;
    Check(ModelParts(l).size() == 20 && ModelParts(l).front() == 0x10 && ModelParts(l).back() == 0x2B, "frozen: the 20 parts of 0x80300C0C");
    const std::vector<uint32_t> skipped = ModelParts(l, {0x27, 0x2B});
    Check(skipped.size() == 18 && std::find(skipped.begin(), skipped.end(), 0x27) == skipped.end(), "frozen: the character's parts skipped");
}

void Models() {
    statuses::Plan plan;
    for (uint32_t i = 0; i < 6; ++i) {
        statuses::Entry e = Added(registry::Kind::Status, 0x20 + i, "m:s" + std::to_string(i), "m");
        e.look.modelFile = "models/" + std::to_string(i) + ".gmf";
        if (i == 1) e.look.motionFile = "models/1.gaf";
        plan.statuses.push_back(e);
    }
    statuses::Entry shared = Added(registry::Kind::ItemEffect, 0x10, "m:e", "m");
    shared.look.modelFile = "models/0.gmf";
    plan.effects.push_back(shared);
    statuses::Entry other = Added(registry::Kind::Status, 0x26, "n:s", "n");
    other.look.model = 0xD;
    plan.statuses.push_back(other);
    std::vector<ReportLine> report;
    const std::vector<ModelFile> models = AssignModels(plan, report);
    Check(models.size() == 5, "five mod models get numbers");
    const uint32_t want[] = {4, 8, 9, 0x2D, 0x2E};
    for (size_t i = 0; i < 5 && i < models.size(); ++i) {
        Check(models[i].number == want[i] && plan.statuses[i].look.model == want[i], "model " + std::to_string(i) + " takes " + std::to_string(want[i]));
    }
    Check(report.size() == 1 && report[0].level == ReportLine::Level::Error && report[0].text.find("five free common model numbers") != std::string::npos,
          "the sixth model is one error");
    Check(!plan.statuses[5].look.model && plan.statuses[5].look.modelFile.empty(), "the sixth look has no model");
    Check(plan.effects[0].look.model == std::optional<uint32_t>(4), "a second look naming the same file shares its number");
    Check(plan.statuses[6].look.model == std::optional<uint32_t>(0xD), "a vanilla model keeps its number");
    Check(models.size() > 1 && models[1].modelEntry == "mod_e_08.gmf" && models[1].motionEntry == "mod_em_08.gaf", "entry names");
    const auto edits = PackEdits(models);
    Check(edits.size() == 1 && edits[0].first == "m" && edits[0].second.pack == kBattlePack, "one battle.pac edit file per mod");
    if (!edits.empty()) {
        const std::vector<PackEditRow>& rows = edits[0].second.rows;
        Check(rows.size() == 6, "a row per model and motion");
        Check(!rows.empty() && rows[0].op == PackOp::Add && rows[0].type == std::optional<uint32_t>(0x21) &&
                  rows[0].keys == std::optional<std::vector<uint32_t>>(std::vector<uint32_t>{0x21, 4, 0, 0}) && rows[0].name == "mod_e_04.gmf",
              "the model row: add, type 0x21, keys [0x21, 4, 0, 0]");
        Check(rows.size() > 2 && rows[2].type == std::optional<uint32_t>(0x22) && rows[2].name == "mod_em_08.gaf", "the motion row: type 0x22");
        const std::filesystem::path full = edits[0].second.toml.parent_path() / std::filesystem::path(std::u8string(rows[0].file.begin(), rows[0].file.end()));
        Check(full == std::filesystem::path("C:/mods/m/models/0.gmf"), "the row's file is the model's absolute path under the folder");
    }
}

void Rules_() {
    statuses::Plan plan;
    statuses::Entry icon = Added(registry::Kind::Status, 0x20, "m:icon", "m");
    icon.look.icon = true;
    statuses::Entry tinted = Added(registry::Kind::Status, 0x21, "m:t", "m");
    tinted.look.tint = Tint(1);
    statuses::Entry keyed;
    keyed.kind = registry::Kind::Status;
    keyed.id = 1;
    keyed.stringId = "vanilla:poison";
    plan.statuses = {icon, tinted, keyed};
    const Rules none = FromPlan(plan);
    Check(none.rules.size() == 1 && none.rules[0].stringId == "m:t" && none.anyTint, "an icon-only look is no rule; a tint is");
    const Rules withKey = FromPlan(plan, {"vanilla:poison"});
    Check(withKey.rules.size() == 2 && withKey.rules[1].stringId == "vanilla:poison", "a provider key adds its entry");
    Check(!FromPlan(statuses::Plan{}).live, "an empty plan is not live");
}

}  // namespace

int main() {
    Ranks();
    Pick();
    Resend();
    Flicker();
    Parts();
    Models();
    Rules_();
    if (g_failures == 0) std::cout << "status look tests passed\n";
    return g_failures == 0 ? 0 : 1;
}
