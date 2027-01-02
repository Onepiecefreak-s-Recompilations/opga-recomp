// Voice sets (runtime/src/mods/chara_voices.cpp, docs/mod-system-phase6.md step 9): the slot names, [voices] with its
// warnings, the lines against an opponent, cue resolution, the offset compensation for a Luffy-based fighter (offset
// 0x780 on variant 2, against main.dol's character.sound_id_offset when OPGA_TEST_DISC_DOL is there), the callers of
// PickVoiceId by return address and the plan from character.toml files.
#include "mods/chara_voices.h"

#include "test_temp_dir.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef OPGA_TEST_DISC_DOL
#define OPGA_TEST_DISC_DOL ""
#endif

using namespace mods;
using namespace mods::voices;

namespace {

int g_failures = 0;
void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::printf("FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

bool Known(const std::string& id) {
    return id == "vanilla:luf" || id == "vanilla:zor" || id == "vanilla:nam" || id == "voice-set:v" || id == "voice-set:w";
}

bool Warned(const std::vector<ReportLine>& report, const std::string& part) {
    for (const ReportLine& line : report) {
        if (line.level == ReportLine::Level::Warning && line.text.find(part) != std::string::npos) return true;
    }
    return false;
}

std::optional<VoiceSet> Parse(const std::string& text, std::vector<ReportLine>& report) {
    return ParseVoices(text, "content/characters/v/character.toml", "voice-set", "voice-set:v", 0x20, &Known, report);
}

void TestSlotNames() {
    Check(SlotOf("hurt") == 0u && SlotOf("attack") == 7u && SlotOf("ko") == 5u && SlotOf("jump") == 14u &&
              SlotOf("support_ride") == 20u,
          "slot names");
    Check(SlotOf("slot15") == 15u && SlotOf("slot0x17") == 23u && SlotOf("slot7") == 7u, "slot<n>");
    Check(!SlotOf("slot24") && !SlotOf("slot") && !SlotOf("taunt") && !SlotOf("slotx"), "no slot");
    Check(SlotName(7) == "attack" && SlotName(15) == "slot15" && SlotName(21) == "slot21", "SlotName");
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) Check(SlotOf(SlotName(slot)) == slot, "round trip " + SlotName(slot));
}

void TestParse() {
    std::vector<ReportLine> report;
    const auto set = Parse(R"([character]
base = "vanilla:luf"

[voices]
intro = "hello"
win = ["yes", "yay", 0x830F]
attack = "hup"
hurt = "ouch"
slot7 = "again"
taunt = "x"
continue = "c"
jump = 12.5
)", report);
    Check(set.has_value(), "parsed");
    if (!set) return;
    Check(set->intro.any.entries.size() == 1 && set->intro.any.entries[0].text == "hello", "intro");
    Check(set->win.any.entries.size() == 3 && set->win.any.entries[2].number == 0x830F, "win list with a number");
    Check(set->slots[7].entries.size() == 1 && set->slots[7].entries[0].text == "hup", "attack (the first stays)");
    Check(set->slots[0].entries.size() == 1 && set->slots[0].entries[0].text == "ouch", "hurt");
    Check(set->slots[14].Empty(), "jump = 12.5 dropped");
    Check(set->Count() == 4, "count " + std::to_string(set->Count()));
    Check(Warned(report, "'slot7' names slot 7 (attack) a second time"), "duplicate slot warning");
    Check(Warned(report, "'taunt' is no event kind"), "unknown kind warning");
    Check(Warned(report, "continue: no picker of phase 6"), "continue warning");
    Check(Warned(report, "jump: a cue id"), "wrong type warning");
    for (const ReportLine& line : report) Check(line.mod == "voice-set" && line.text.rfind("content/characters/v/character.toml:", 0) == 0,
                                                "report line " + line.text);

    std::vector<ReportLine> none;
    Check(!Parse("[character]\nbase = \"vanilla:luf\"\n", none).has_value() && none.empty(), "no [voices]");
    Check(!Parse("[voices\n", none).has_value(), "bad TOML: nothing (CollectContent reports it)");
}

void TestAgainst() {
    std::vector<ReportLine> report;
    const auto set = Parse(R"([voices.intro]
any = "hello"
zor = "zoro_line"
w = "rival"
"voice-set:v" = "mirror"
usopp = "nobody"

[voices.win]
nam = ["a", "b"]
)", report);
    Check(set.has_value(), "parsed against");
    if (!set) return;
    Check(set->intro.against.count("vanilla:zor") == 1 && set->intro.against.count("voice-set:w") == 1 &&
              set->intro.against.count("voice-set:v") == 1 && set->intro.against.size() == 3,
          "opponent keys: a vanilla code, a fighter of the mod, a string id");
    Check(Warned(report, "intro.usopp: 'usopp' is no fighter"), "unknown opponent");
    Ask ask;
    ask.line = true;
    ask.which = Line::Intro;
    ask.opponents = {"voice-set:x", "vanilla:zor"};  // an extended opponent based on Zolo
    const Choice* zoro = Find(*set, ask);
    Check(zoro != nullptr && zoro->entries[0].text == "zoro_line", "the opponent's base matches");
    ask.opponents = {"vanilla:luf"};
    const Choice* any = Find(*set, ask);
    Check(any != nullptr && any->entries[0].text == "hello", "any for other opponents");
    ask.which = Line::Win;
    Check(Find(*set, ask) == nullptr, "win: no line against Luffy, no any");
    ask.opponents = {"vanilla:nam"};
    const Choice* nami = Find(*set, ask);
    Check(nami != nullptr && nami->entries.size() == 2, "win against Nami");
    Ask slot;
    slot.slot = 7;
    Check(Find(*set, slot) == nullptr, "no slot line");
}

void TestResolve() {
    const CueResolver resolver = [](const std::string& mod, std::string_view text, std::string* why) -> std::optional<uint32_t> {
        if (mod == "voice-set" && text == "hello") return 0xA581u;
        if (text == "voice-set:hup") return 0xA583u;
        if (text == "big") return 0xFFFFu;
        if (why) *why = "no cue '" + std::string(text) + "'";
        return std::nullopt;
    };
    std::string why;
    Check(Resolve({"hello", -1}, "voice-set", resolver, &why) == 0xA581u, "own cue");
    Check(Resolve({"voice-set:hup", -1}, "other", resolver, &why) == 0xA583u, "another mod's cue");
    Check(Resolve({"", 0x830F}, "voice-set", resolver, &why) == 0x830Fu, "a number");
    Check(!Resolve({"missing", -1}, "voice-set", resolver, &why) && why == "no cue 'missing'", "missing cue: " + why);
    Check(!Resolve({"big", -1}, "voice-set", resolver, &why) && why.find("no sound id") != std::string::npos, "0xFFFF refused");
    Check(!Resolve({"hello", -1}, "voice-set", CueResolver{}, &why), "no resolver");
    Check(Describe({"hello", -1}) == "hello" && Describe({"", 0x830F}) == "0x830F", "Describe");
}

uint32_t Be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

void TestCompensation() {
    // A Luffy-based fighter copies Luffy's row of character.sound_id_offset (0x80302568, 3 u16 per id; tables: vanilla):
    // variant 2 (luf_e, against Crocodile, Arlong or Eneru) is 0x780.
    uint32_t offset = 0x780;
    std::ifstream file(OPGA_TEST_DISC_DOL, std::ios::binary);
    std::vector<uint8_t> dol((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (dol.size() < 0x100) {
        std::printf("voices: no main.dol at %s; the offset row is not checked against it\n", OPGA_TEST_DISC_DOL);
    } else {
        const uint32_t at = 0x80302568 + 6 * 0 + 2 * 2;
        bool found = false;
        for (uint32_t i = 0; i < 18; ++i) {
            const uint32_t fileOffset = Be32(&dol[4 * i]), start = Be32(&dol[0x48 + 4 * i]), length = Be32(&dol[0x90 + 4 * i]);
            if (length != 0 && at >= start && at + 2 <= start + length) {
                const uint8_t* p = dol.data() + fileOffset + (at - start);
                offset = uint32_t{p[0]} << 8 | p[1];
                found = true;
            }
        }
        Check(found && offset == 0x780, "main.dol: Luffy's variant-2 sound offset " + std::to_string(offset));
    }
    Check(Compensate(0xA581, offset) == 0x9E01u, "compensate 0xA581 - 0x780");
    Check(Heard(Compensate(0xA581, offset), offset) == 0xA581u, "the caller plays the cue's own id");
    Check(Compensate(kNone, offset) == kNone && Heard(kNone, offset) == kNone, "no line stays no line");
    Check(Compensate(0x10, 0x780) == 0xF890u && Heard(0xF890, 0x780) == 0x10u, "wraps in 16 bits");
    Check(Compensate(0x9B, 0) == 0x9Bu, "no offset (PlayVoiceEntry5)");
}

void TestCallers() {
    Check(CallerOf(0x80097864) == Caller::PlayVoice && CallerOf(0x80097720) == Caller::PlayVoiceWithOption &&
              CallerOf(0x8003F650) == Caller::DamageMain && CallerOf(0x80095EF4) == Caller::KoVoice &&
              CallerOf(0x80097860) == Caller::Other,
          "callers by return address");
    Check(AddsOffset(Caller::PlayVoice) && AddsOffset(Caller::PlayVoiceWithOption) && AddsOffset(Caller::DamageMain) &&
              !AddsOffset(Caller::KoVoice) && !AddsOffset(Caller::Other),
          "which callers add the offset");
    Check(std::string(CallerName(Caller::KoVoice)) == "PlayVoiceEntry5", "caller name");
}

void TestPlan() {
    // Its own folder (P246: a fixed %TEMP%/opga_voice_tests was shared by every process and checkout).
    const test::TestFolder folder("opga_voice_tests", "plan");
    const std::filesystem::path& dir = folder.path();
    const std::filesystem::path with = dir / "with.toml", without = dir / "without.toml";
    std::ofstream(with) << "[character]\nbase = \"vanilla:luf\"\n[voices]\nintro = \"hello\"\nhurt = \"ouch\"\n";
    std::ofstream(without) << "[character]\nbase = \"vanilla:luf\"\n";
    std::vector<ReportLine> report;
    const voices::Plan plan = BuildPlan({{0x20, "voice-set:v", "voice-set", with, "content/characters/v/character.toml"},
                                 {0x21, "voice-set:w", "voice-set", without, "content/characters/w/character.toml"},
                                 {0x22, "voice-set:x", "voice-set", dir / "missing.toml", "content/characters/x/character.toml"}},
                                &Known, report);
    Check(plan.sets.size() == 1 && plan.For(0x20) != nullptr && plan.For(0x21) == nullptr && plan.For(0x22) == nullptr, "plan");
    if (const VoiceSet* set = plan.For(0x20)) Check(set->fighter == "voice-set:v" && set->Count() == 2, "plan set");
    Check(report.empty(), "plan report");
}

}  // namespace

int main() {
    TestSlotNames();
    TestParse();
    TestAgainst();
    TestResolve();
    TestCompensation();
    TestCallers();
    TestPlan();
    if (g_failures == 0) std::printf("opga_voice_tests: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
