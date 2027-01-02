// The look of statuses and item effects, the parts without guest memory (runtime/include/mods/status_look.h; mod
// system phase 9 step 13): the rules, the tint priority, the model parts and the mod models' numbers and pack rows.
#include "mods/status_look.h"

#include <algorithm>
#include <cstdio>
#include <map>

namespace mods::status_look {

namespace {

std::string Hex2(uint32_t v) {
    char b[8];
    std::snprintf(b, sizeof(b), "%02x", v);
    return b;
}

bool HasLook(const statuses::Look& l) { return l.Any(); }

}  // namespace

int RankOfMode(uint8_t mode) {
    switch (mode) {
        case 1: return 4;
        case 2: return 3;
        case 3:
        case 4: return 2;
        case 5:
        case 6:
        case 7: return 1;
        default: return 0;
    }
}

uint8_t ResendMode(uint8_t gameMode, bool on7, bool on6, bool on5) {
    const std::pair<uint8_t, bool> modes[3] = {{7, on7}, {6, on6}, {5, on5}};
    for (const auto& [mode, on] : modes) {
        if (mode != gameMode && !on) return mode;
    }
    return gameMode == 7 ? 6 : 7;
}

std::optional<int32_t> GameFade(uint8_t prev, uint8_t mode) {
    if (mode >= 5 && mode <= 7) return 30;   // li r29,0x1e 8008250C, 80082568, 800825D4
    if (mode >= 1 && mode <= 4) return 0;    // li r29,0 800823CC, 80082408, 800824BC
    if (mode != 0) return std::nullopt;      // UpdateTint picks nothing else
    if (prev >= 3 && prev <= 7) return 30;   // 80082628
    if (prev == 1 || prev == 2 || prev == 8) return 0;   // 80082630
    return std::nullopt;                     // bge 80082634 at 80082624: r29 is UpdatePreAction's
}

Rules FromPlan(const statuses::Plan& plan, const std::vector<std::string>& providerKeys) {
    Rules out;
    for (const std::vector<statuses::Entry>* list : {&plan.statuses, &plan.effects}) {
        for (const statuses::Entry& e : *list) {
            const bool keyed = std::find(providerKeys.begin(), providerKeys.end(), e.stringId) != providerKeys.end();
            if (e.readOnly || (!HasLook(e.look) && !keyed)) continue;
            Rule r;
            r.kind = e.kind;
            r.id = e.id;
            r.stringId = e.stringId;
            r.soundMod = e.soundMod;
            r.look = e.look;
            out.anyTint = out.anyTint || r.look.tint.has_value() || keyed;
            out.rules.push_back(std::move(r));
        }
    }
    out.live = !out.rules.empty();
    return out;
}

std::optional<size_t> PickTint(const std::vector<TintCandidate>& on, uint8_t gameMode, uint32_t gameOrder) {
    const TintCandidate* best = nullptr;
    for (const TintCandidate& c : on) {
        if (best == nullptr) {
            best = &c;
            continue;
        }
        if (c.tint.priority != best->tint.priority) {
            if (c.tint.priority > best->tint.priority) best = &c;
        } else if (c.order != best->order) {
            if (c.order > best->order) best = &c;
        } else if (c.effect != best->effect ? !c.effect : c.id < best->id) {
            best = &c;
        }
    }
    if (best == nullptr) return std::nullopt;
    const int rank = RankOfMode(gameMode);
    const int p = best->tint.priority;
    if (p > rank || (p == rank && (rank == 0 || (rank == 1 && best->order > gameOrder)))) return best->rule;
    return std::nullopt;
}

void TintColour(const statuses::LookTint& t, uint32_t framesOn, uint8_t out[3]) {
    const bool second = t.flicker && t.flickerFrames > 0 && (framesOn / static_cast<uint32_t>(t.flickerFrames)) % 2 == 1;
    for (int i = 0; i < 3; ++i) out[i] = second ? t.flickerColour[i] : t.colour[i];
}

std::vector<uint32_t> ModelParts(const statuses::Look& l, const std::vector<uint32_t>& skip) {
    std::vector<uint32_t> parts;
    if (l.frozenParts) {
        for (const uint32_t p : kFrozenParts) {
            if (std::find(skip.begin(), skip.end(), p) == skip.end()) parts.push_back(p);
        }
    } else if (!l.modelParts.empty()) {
        parts = l.modelParts;
    } else {
        parts.push_back(kDefaultModelPart);
    }
    return parts;
}

std::vector<ModelFile> AssignModels(statuses::Plan& plan, std::vector<ReportLine>& report) {
    std::vector<ModelFile> out;
    std::map<std::pair<std::string, std::string>, uint32_t> byFile;  // (mod, file) -> number
    size_t next = 0;
    for (std::vector<statuses::Entry>* list : {&plan.statuses, &plan.effects}) {
        for (statuses::Entry& e : *list) {
            statuses::Look& l = e.look;
            if (l.modelFile.empty()) continue;
            const auto key = std::make_pair(e.lookMod, l.modelFile);
            const auto found = byFile.find(key);
            if (found != byFile.end()) {
                l.model = found->second;
                continue;
            }
            if (next >= std::size(statuses::kFreeCommonModels)) {
                report.push_back({ReportLine::Level::Error, e.lookMod,
                                  e.file + ": look.model " + l.modelFile + " of " + e.stringId +
                                      " refused: the five free common model numbers (4, 8, 9, 0x2D, 0x2E) are taken (a larger "
                                      "common model bank is not built, docs/mod-system-phase9.md L5)"});
                l.modelFile.clear();
                l.motionFile.clear();
                l.model.reset();
                continue;
            }
            ModelFile m;
            m.mod = e.lookMod;
            m.stringId = e.stringId;
            m.number = statuses::kFreeCommonModels[next++];
            m.model = e.lookFolder / std::filesystem::path(l.modelFile);
            if (!l.motionFile.empty()) m.motion = e.lookFolder / std::filesystem::path(l.motionFile);
            m.modelEntry = "mod_e_" + Hex2(m.number) + ".gmf";
            if (!l.motionFile.empty()) m.motionEntry = "mod_em_" + Hex2(m.number) + ".gaf";
            l.model = m.number;
            byFile[key] = m.number;
            out.push_back(std::move(m));
        }
    }
    return out;
}

std::vector<std::pair<std::string, PackEditFile>> PackEdits(const std::vector<ModelFile>& models) {
    std::vector<std::pair<std::string, PackEditFile>> out;
    for (const ModelFile& m : models) {
        auto it = std::find_if(out.begin(), out.end(), [&](const auto& p) { return p.first == m.mod; });
        if (it == out.end()) {
            PackEditFile file;
            file.pack = kBattlePack;
            // Rows name their files by absolute path; BuildPack reads folder / file (the folder of `toml`).
            file.toml = m.model.root_path() / "status-look.pack.toml";
            file.shown = "look.model of " + m.stringId + " (battle/battle.pac)";
            out.push_back({m.mod, std::move(file)});
            it = std::prev(out.end());
        }
        const auto row = [&](const std::filesystem::path& path, const std::string& name, uint32_t type) {
            PackEditRow r;
            r.name = name;
            r.op = PackOp::Add;
            r.type = type;
            r.keys = std::vector<uint32_t>{type, m.number, 0, 0};
            const std::u8string text = path.lexically_relative(path.root_path()).generic_u8string();
            r.file = std::string(text.begin(), text.end());
            it->second.rows.push_back(std::move(r));
        };
        row(m.model, m.modelEntry, 0x21);
        if (!m.motion.empty()) row(m.motion, m.motionEntry, 0x22);
    }
    return out;
}

}  // namespace mods::status_look
