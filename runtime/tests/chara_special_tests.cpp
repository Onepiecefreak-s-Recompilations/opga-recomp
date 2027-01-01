// Fighter special slots (runtime/src/mods/chara_special.cpp; docs/mod-system-phase6.md I12, step 11) on a fake
// character.special_hooks copy in a buffer, with the real thunk pool and hub: thunks written only into the provided words
// of the keyed fighter's row (no write at all without a provider), a key that names no fighter or lies past the copy,
// exclusivity, the thunk's call (fields, vanilla() on the saved word with the game's registers, on a null word, a
// provider that skips it), the frame count, the bindings (vanilla() required for init and release). And the answers of
// the base-keyed switches (runtime/src/mods/chara_switches.cpp, I11): support_class, the entrant masks.
#include "mods_test_support.h"

#include "mods/chara_special.h"
#include "mods/chara_switches.h"
#include "mods/script_bindings.h"
#include "mods/tables.h"
#include "mods/thunks.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace special = mods::chara_special;
namespace switches = mods::chara_switches;
namespace thunks = mods::thunks;
using test::Check;

namespace {

struct GameCall {
    uint32_t address, r3, r4, r1;
};
std::vector<GameCall> g_gameCalls;
std::map<uint32_t, uint32_t> g_words;  // guest words the thunks read (fighter +8)

}  // namespace

void mods::chara_special::detail::CallGame(uint32_t address, const CpuContext& caller) {
    g_gameCalls.push_back({address, caller.gpr[3], caller.gpr[4], caller.gpr[1]});
}
bool mods::chara_special::detail::ReadWord(uint32_t address, uint32_t& value) {
    const auto it = g_words.find(address);
    if (it == g_words.end()) return false;
    value = it->second;
    return true;
}

namespace {

class Buffer final : public mods::tables::GuestMemory {
public:
    Buffer(uint32_t base, size_t size) : base_(base), bytes_(size, 0) {}
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        if (address < base_ || address - base_ + size > bytes_.size()) return false;
        for (size_t i = 0; i < size; ++i) out[i] = bytes_[address - base_ + i];
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        if (address < base_ || address - base_ + size > bytes_.size()) return false;
        for (size_t i = 0; i < size; ++i) bytes_[address - base_ + i] = in[i];
        return true;
    }
    std::vector<uint8_t> Bytes() const { return bytes_; }

private:
    uint32_t base_;
    std::vector<uint8_t> bytes_;
};

constexpr uint32_t kCopy = 0x81800000u;
constexpr uint32_t kStride = 0xCu;
constexpr uint32_t kRows = 0x40;

uint32_t Read32(const Buffer& memory, uint32_t address) {
    uint8_t b[4] = {};
    memory.Read(address, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}
void Write32(Buffer& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    memory.Write(address, b, 4);
}
uint32_t WordAt(const Buffer& memory, uint32_t id, uint32_t slot) { return Read32(memory, kCopy + id * kStride + slot * 4); }

// The DOL's words (Usopp 3, Crocodile 9, Mihawk 0xE; Release 0 everywhere) and the extended 0x20 with Crocodile's (the fill).
Buffer MakeCopy() {
    Buffer memory(kCopy, kRows * kStride);
    const auto row = [&](uint32_t id, uint32_t init, uint32_t update) {
        Write32(memory, kCopy + id * kStride, init);
        Write32(memory, kCopy + id * kStride + 8, update);
    };
    row(3, 0x8008208Cu, 0x80082088u);
    row(9, 0x800821D0u, 0x80082098u);
    row(0xE, 0x8008207Cu, 0x8008204Cu);
    row(0x20, 0x800821D0u, 0x80082098u);
    return memory;
}

std::optional<uint32_t> Resolve(const std::string& fighter) {
    static const std::map<std::string, uint32_t> ids = {{"vanilla:luf", 0}, {"vanilla:uso", 3}, {"vanilla:crc", 9},
                                                        {"mod-a:sand", 0x20}, {"mod-a:far", 0x7F}};
    const auto it = ids.find(fighter);
    if (it == ids.end()) return std::nullopt;
    return it->second;
}

void Reset() {
    special::detail::ResetForTests();
    switches::detail::ResetForTests();
    test::Reset();
    thunks::ResetForTests();
    g_gameCalls.clear();
    g_words.clear();
}

void Freeze() {
    mods::HookHub::Freeze();
    thunks::Freeze();
}

using Vanilla = special::SlotPoint::Vanilla;

void NoProviderWritesNothing() {
    Reset();
    Freeze();
    Buffer memory = MakeCopy();
    const std::vector<uint8_t> before = memory.Bytes();
    const special::InstallResult result = special::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.empty() && result.problems.empty(), "no provider: nothing installed, no problem");
    Check(memory.Bytes() == before, "no provider: the copy is byte-identical");
    Check(thunks::Taken().empty(), "no provider: no thunk taken");
    Check(special::Plan(&Resolve).empty() && special::CountLines().empty(), "no provider: nothing planned, no count line");
}

void WritesOnlyProvidedWords() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    auto pass = [](special::Call& call, const Vanilla& vanilla) { vanilla(call); };
    special::Point(special::Update).Provide(a, "mod-a:sand", pass);
    special::Point(special::Release).Provide(a, "mod-a:sand", pass);   // a 0 word
    special::Point(special::Init).Provide(a, "vanilla:uso", pass);
    special::Point(special::Update).Provide(a, "mod-a:nobody", pass);  // names no fighter
    special::Point(special::Init).Provide(a, "mod-a:far", pass);       // past the copy's rows
    Freeze();
    Buffer memory = MakeCopy();
    const std::vector<uint8_t> before = memory.Bytes();
    const special::InstallResult result = special::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.size() == 3, "three words installed");
    Check(result.problems.size() == 2, "two problems: the unknown key and the row past the copy");
    bool nobody = false, far = false;
    for (const std::string& p : result.problems) {
        nobody = nobody || p.find("fighter.special.update: the key 'mod-a:nobody' (mod-a) names no fighter") == 0;
        far = far || p.find("mod-a:far (0x7F) has no row in the character.special_hooks copy") != std::string::npos;
    }
    Check(nobody && far, "the problems name the point, key and mod, and the row");
    for (const thunks::Thunk& thunk : thunks::Taken()) Check(thunk.owner == special::kOwner, "thunks of runtime:chara-special");
    bool update = false, release = false, uso = false;
    for (const special::Installed& at : result.installed) {
        Check(thunks::IsThunk(at.thunk) && WordAt(memory, at.id, at.slot) == at.thunk, "an installed word is its thunk");
        if (at.fighter == "mod-a:sand" && at.slot == special::Update) update = at.word == 0x80082098u && at.row == kCopy + 0x20 * kStride;
        if (at.fighter == "mod-a:sand" && at.slot == special::Release) release = at.word == 0;
        if (at.fighter == "vanilla:uso" && at.slot == special::Init) uso = at.word == 0x8008208Cu;
    }
    Check(update && release && uso, "the saved words: Crocodile's Update (the fill's), 0, Usopp's Init");
    Check(WordAt(memory, 9, special::Update) == 0x80082098u && WordAt(memory, 0x20, special::Init) == 0x800821D0u,
          "the base's own row and the unprovided word keep their words");
    std::vector<uint8_t> after = memory.Bytes();
    for (const uint32_t offset : {0x20 * kStride + 8, 0x20 * kStride + 4, 3 * kStride}) {
        for (uint32_t i = 0; i < 4; ++i) after[offset + i] = before[offset + i];
    }
    Check(after == before, "only the provided words changed");
}

void Exclusive() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    const mods::OwnerId b = mods::HookHub::RegisterOwner("mod-b", mods::Tier::User);
    auto pass = [](special::Call& call, const Vanilla& vanilla) { vanilla(call); };
    special::Point(special::Update).Provide(a, "vanilla:crc", pass);
    Check(test::Throws<mods::HookError>([&] { special::Point(special::Update).Provide(b, "vanilla:crc", pass); },
                                        "mod-b provides it without override = true, but mod-a already provides it"),
          "a second provider of a (fighter, slot) without override is the hub's error");
    special::Point(special::Update).Provide(b, "vanilla:crc", pass, true);
    special::Point(special::Init).Provide(b, "vanilla:crc", pass);
    Freeze();
    Check(mods::HookHub::Owner(special::Point(special::Update).Holder("vanilla:crc")).id == "mod-b",
          "with override the later mod runs first");
    Buffer memory = MakeCopy();
    Check(special::Install(memory, kCopy, kRows, kStride, &Resolve).installed.size() == 2, "one thunk per (fighter, slot)");
}

void ThunkCall() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    std::vector<std::string> seen;
    special::Point(special::Init).Provide(a, "mod-a:sand", [&](special::Call& call, const Vanilla& vanilla) {
        seen.push_back("init " + call.fighter + " id " + std::to_string(call.id) + " player " + std::to_string(call.player) +
                       " work " + std::to_string(call.work) + " row " + std::to_string(call.row));
        vanilla(call);
    });
    special::Point(special::Update).Provide(a, "mod-a:sand", [&](special::Call& call, const Vanilla& vanilla) {
        seen.push_back("update " + std::to_string(call.frame));
        if (call.frame != 2) vanilla(call);  // frame 2 skips the game's function
    });
    special::Point(special::Release).Provide(a, "mod-a:sand", [&](special::Call& call, const Vanilla& vanilla) {
        seen.push_back("release");
        vanilla(call);
    });
    Freeze();
    Buffer memory = MakeCopy();
    Check(special::Install(memory, kCopy, kRows, kStride, &Resolve).installed.size() == 3, "three words installed");
    constexpr uint32_t kChara = 0x80D00000u;
    g_words[kChara + 8] = 1;
    CpuContext cpu{};
    cpu.gpr[1] = 0x80F00000u;
    cpu.gpr[3] = kChara;
    cpu.gpr[4] = 0x803009D8u;  // Init passes the table
    cpu.gpr[31] = 0x1234u;
    Check(test::Call(WordAt(memory, 0x20, special::Init), cpu), "the Init thunk is registered");
    Check(seen.size() == 1 && seen[0] == "init mod-a:sand id 32 player 1 work " + std::to_string(kChara) + " row " +
                                             std::to_string(0x803009D8u),
          "init: fighter, id, player (+8), work (r3), row (r4)");
    Check(g_gameCalls.size() == 1 && g_gameCalls[0].address == 0x800821D0u && g_gameCalls[0].r3 == kChara &&
              g_gameCalls[0].r4 == 0x803009D8u && g_gameCalls[0].r1 == 0x80F00000u,
          "vanilla(): Crocodile's Init with the game's registers");
    Check(cpu.gpr[3] == kChara && cpu.gpr[31] == 0x1234u, "the thunk keeps r3 and r31");
    g_gameCalls.clear();
    seen.clear();
    cpu.gpr[4] = kCopy + 0x20 * kStride;
    for (int i = 0; i < 3; ++i) test::Call(WordAt(memory, 0x20, special::Update), cpu);
    Check((seen == std::vector<std::string>{"update 1", "update 2", "update 3"}), "update: the frame counts since Init");
    Check(g_gameCalls.size() == 2 && g_gameCalls[0].address == 0x80082098u && g_gameCalls[0].r4 == kCopy + 0x20 * kStride,
          "update: Crocodile's Update ran twice (frame 2 skipped it)");
    g_gameCalls.clear();
    test::Call(WordAt(memory, 0x20, special::Release), cpu);
    Check(g_gameCalls.empty(), "release: vanilla() of a 0 word calls nothing");
    const special::Counts counts = special::CountsOf(0x20);
    Check(counts.calls[0] == 1 && counts.vanilla[0] == 1 && counts.nonzero[0] == 1 && counts.calls[2] == 3 &&
              counts.vanilla[2] == 2 && counts.nonzero[2] == 2 && counts.calls[1] == 1 && counts.vanilla[1] == 1 &&
              counts.nonzero[1] == 0,
          "the counts: calls, vanilla() runs, game words run");
    const std::vector<std::string> lines = special::CountLines();
    Check(lines.size() == 1 && lines[0] == "mod-a:sand (0x20): init 1/1/1, release 1/1/0, update 3/2/2 (calls / vanilla / game word)",
          ("the count line: " + (lines.empty() ? std::string("none") : lines[0])).c_str());
    test::Call(WordAt(memory, 0x20, special::Init), cpu);
    seen.clear();
    test::Call(WordAt(memory, 0x20, special::Update), cpu);
    Check(seen.size() == 1 && seen[0] == "update 1", "a second Init starts the frame count again");
}

void Bindings() {
    namespace b = mods::scripts::bindings;
    b::detail::ResetBindingsForTesting();
    special::Bind();
    const char* names[special::kSlotCount] = {"fighter.special.init", "fighter.special.release", "fighter.special.update"};
    for (uint32_t slot = 0; slot < special::kSlotCount; ++slot) {
        Check(std::string(special::PointName(slot)) == names[slot], "a point per slot");
        const b::Binding* binding = b::Find(names[slot]);
        Check(binding != nullptr, "a binding per slot");
        if (binding == nullptr) continue;
        Check(binding->kind == mods::HookKind::Provider && binding->key == b::ValueType::String &&
                  binding->value == b::ValueType::Nil,
              "a provider keyed by the fighter's string id, no result");
        Check(binding->vanillaRequired == (slot != special::Update), "vanilla() required for init and release");
        Check(binding->FindField("fighter") && binding->FindField("id") && binding->FindField("player") &&
                  binding->FindField("work"),
              "fields fighter, id, player, work");
        Check((binding->FindField("frame") != nullptr) == (slot == special::Update), "frame on update only");
    }
    Check(test::Throws<std::out_of_range>([] { special::Point(3); }, "fighter special slot 3"), "Point() past the slots");
}

// ---- the switches (I11) ----

void SupportClass() {
    Reset();
    using F = switches::Fighter;
    // The vanilla classes of Support::Init's table 0x8033FDA0.
    const uint32_t classes[0x18] = {1, 1, 0, 0, 1, 0, 2, 2, 2, 2, 1, 1, 0, 3, 2, 2, 2, 1, 1, 3, 0, 1, 0, 1};
    bool vanilla = true;
    for (uint32_t id = 0; id < 0x18; ++id) vanilla = vanilla && switches::VanillaSupportClass(id) == classes[id];
    Check(vanilla && switches::VanillaSupportClass(0x20) == 0, "the vanilla classes, 0 above 0x17");
    for (uint32_t c = 0; c < switches::kClassCount; ++c) {
        Check(switches::VanillaSupportClass(switches::kClassIds[c]) == c, "kClassIds[c] has class c");
    }
    const F luf{true, true, 0, "mod-a:luf", 1, true};
    Check(switches::SupportClassId(luf, 0x20) == 0x0, "a fighter based on Luffy (class 1) gets Luffy's id, class 1");
    const F krk{true, true, 0xD, "mod-a:krk", 3, true};
    Check(switches::SupportClassId(krk, 0x21) == 0xD, "class 3: Krieg's id");
    const F none{true, true, -1, "mod-a:none", 0, false};
    Check(switches::SupportClassId(none, 0x22) == 0x22, "class 0 (no base): the game's default already is 0");
    const F vanillaLuf{true, false, -1, "vanilla:luf", 1, true};
    Check(switches::SupportClassId(vanillaLuf, 0) == 0, "a vanilla fighter with its own class: the game's id");
    const F edited{true, false, -1, "vanilla:luf", 2, true};
    Check(switches::SupportClassId(edited, 0) == 0x6, "a vanilla fighter whose class a mod changed: Smoker's id");
    const F wild{true, true, 0, "mod-a:wild", 7, true};
    Check(switches::SupportClassId(wild, 0x23) == 0x23, "a class above 3 is taken as 0 (the default)");
    Check(switches::SupportClassId(F{}, 0x24) == 0x24, "an unknown id: the game's");
}

void EntrantMasks() {
    using F = switches::Fighter;
    const F luf{true, true, 0, "mod-a:luf", 1, true};      // based on Luffy, pirate
    const F smk{true, true, 6, "mod-a:smk", 2, false};     // based on Smoker, not a pirate
    const F none{true, true, -1, "mod-a:none", 0, true};   // no base
    const F zor{true, false, -1, "vanilla:zor", 1, true};  // vanilla
    switches::Entrant two[2] = {{0x20, luf}, {0x1, zor}};
    // The body matched Zolo (bit 1 of the mask) as entrant 1, the loser.
    const switches::Masks body{0x2, 0, 0x2, 0x2};
    switches::Masks out = switches::AddExtendedEntrants((1u << 0) | (1u << 1), two, 2, 0, body);
    Check(out.result == 0x3 && out.won == 0x1 && out.other == 0x2 && out.pirate == 0x3,
          "an extended entrant matches by its base's bit (Luffy), wins, is a pirate");
    out = switches::AddExtendedEntrants(1u << 1, two, 2, 0, body);
    Check(out.result == 0x2 && out.won == 0 && out.pirate == 0x2, "its base's bit not in the mask: no match");
    switches::Entrant other[2] = {{0x21, smk}, {0x22, none}};
    out = switches::AddExtendedEntrants(0xFFFFFFFFu, other, 2, 1, switches::Masks{});
    Check(out.result == 0x1 && out.other == 0x1 && out.won == 0 && out.pirate == 0,
          "Smoker's fighter matches (other, not a pirate); a base-less fighter matches nothing");
    out = switches::AddExtendedEntrants(0xFFFFFFFFu, other, 1, 0, switches::Masks{});
    Check(out.result == 0x1 && out.won == 0x1, "the count bounds the entrants");
}

}  // namespace

int main() {
    NoProviderWritesNothing();
    WritesOnlyProvidedWords();
    Exclusive();
    ThunkCall();
    Bindings();
    SupportClass();
    EntrantMasks();
    Reset();
    if (test::g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", test::g_failures);
        return 1;
    }
    std::printf("chara special tests passed\n");
    return 0;
}
