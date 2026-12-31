// Group battle (mods/points/battle.h): battle.tick, battle.damage, battle.hit_result, battle.clock, and the
// once-per-event points battle.start, battle.round_start, battle.ko and battle.end, with their script bindings.
#include "mods/points/battle.h"

#include "memory.h"
#include "mods/points/ai.h"
#include "mods/points/stage.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

OPGA_SITE(game_BattleMain__Update)            // 800A2EBC
OPGA_SITE(game_CharaParam__ChangeHp)          // 80092F88
OPGA_SITE(game_HitContMan__ResolveHitResult)  // 800543A0
OPGA_SITE(game_BattleMain__UpdateTimer)       // 800A2C38
OPGA_SITE(game_Battle__Create)                // 800522C0
OPGA_SITE(game_BattleMain__Create)            // 800A3D00
OPGA_SITE(game_BattleMain__CheckKnockout)     // 800A2958
OPGA_SITE(game_Battle__SetBattleOver)         // 800501D4

namespace mods::points::battle {

EventPoint<Tick> tick("battle.tick");
PhasedFilterPoint<Damage> damage("battle.damage");
PhasedFilterPoint<HitResult> hitResult("battle.hit_result");
PhasedFilterPoint<Clock> clock("battle.clock");
EventPoint<Start> start("battle.start");
EventPoint<Round> roundStart("battle.round_start");
EventPoint<Ko> ko("battle.ko");
EventPoint<End> end("battle.end");

namespace {

namespace bindings = ::mods::scripts::bindings;

// The battle parameter block, or 0 (outside a battle).
uint32_t Params() {
    uint32_t params = 0;
    return Memory::TryRead32(kBattleParamPtr, params) ? params : 0;
}

// A word of the parameter block (every field the points read is a word: lwz in the BattleParam getters); -1 without a
// block, as the getters return.
int32_t ParamWord(uint32_t offset) {
    const uint32_t params = Params();
    uint32_t value = 0;
    if (params == 0 || !Memory::TryRead32(params + offset, value)) return -1;
    return static_cast<int32_t>(value);
}

float ParamFloat(uint32_t offset) {
    const uint32_t params = Params();
    uint32_t bits = 0;
    if (params == 0 || !Memory::TryRead32(params + offset, bits)) return 0.0f;
    float value;
    static_assert(sizeof(value) == sizeof(bits));
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

Player ReadPlayer(uint32_t index) {
    const uint32_t at = index * 4;
    return Player{ParamWord(0x64 + at), ParamWord(0x6C + at), ParamWord(0x74 + at), ParamWord(0x7C + at)};
}

// --- phase 0 sites ------------------------------------------------------------------------------------------------

void UpdateAdapter(CpuContext* cpu) {
    Tick ctx{cpu, cpu->gpr[3]};
    tick.Fire(ctx);
    Sites::Base(site::game_BattleMain__Update)(cpu);
}

void ChangeHpAdapter(CpuContext* cpu) {
    const int32_t amount = static_cast<int16_t>(cpu->gpr[4]);
    Damage ctx{cpu, cpu->gpr[3], amount, amount};
    damage.Run(ctx, [cpu, amount](Damage& call) {
        if (call.amount != amount) cpu->gpr[4] = static_cast<uint32_t>(call.amount);
        Sites::Base(site::game_CharaParam__ChangeHp)(cpu);
    });
}

void ResolveHitResultAdapter(CpuContext* cpu) {
    HitResult ctx{cpu, cpu->gpr[3], cpu->gpr[4]};
    hitResult.Run(ctx, [cpu](HitResult&) { Sites::Base(site::game_HitContMan__ResolveHitResult)(cpu); });
}

void UpdateTimerAdapter(CpuContext* cpu) {
    const uint32_t controller = cpu->gpr[3];
    uint32_t bits = 0;
    float before = 0.0f;
    if (controller != 0 && Memory::TryRead32(controller + 0xC, bits)) std::memcpy(&before, &bits, sizeof(before));
    Clock ctx{cpu, controller, before};
    clock.Run(ctx, [cpu, controller, before](Clock& call) {
        // A before half that changed `clock` (scripts) is written back; a C++ subscriber that wrote the guest word
        // itself (cheats-menu) left `clock` alone.
        if (call.clock != before && controller != 0) {
            uint32_t out = 0;
            std::memcpy(&out, &call.clock, sizeof(out));
            Memory::TryWrite32(controller + 0xC, out);
        }
        Sites::Base(site::game_BattleMain__UpdateTimer)(cpu);
        // The after halves see the clock the game's step left (phase 3 step 9: a script can tell a tick from a frame the
        // game did not count, the pause menu's).
        uint32_t after = 0;
        if (controller != 0 && Memory::TryRead32(controller + 0xC, after)) std::memcpy(&call.clock, &after, sizeof(after));
    });
}

// --- the once-per-event sites (phase 3 step 8) ----------------------------------------------------------------------

// Battle::Create 800522C0(): after it, Battle::Setup has made the parameter block.
void CreateBattleAdapter(CpuContext* cpu) {
    Sites::Base(site::game_Battle__Create)(cpu);
    if (Params() == 0) return;
    Start ctx{cpu->gpr[3]};
    ctx.type = ParamWord(0x4);
    ctx.adventure = ParamWord(0x8) > 0;
    ctx.stage = ParamWord(0x10);
    ctx.winsNeeded = ParamWord(0x18);
    ctx.p1 = ReadPlayer(0);
    ctx.p2 = ReadPlayer(1);
    start.Fire(ctx);
}

// BattleMain::Create 800A3D00(mode): the round task, or 0 when its work could not be allocated.
void CreateRoundAdapter(CpuContext* cpu) {
    const uint32_t mode = cpu->gpr[3];
    Sites::Base(site::game_BattleMain__Create)(cpu);
    if (cpu->gpr[3] == 0) return;
    Round ctx{cpu->gpr[3], mode, ParamWord(0x17C), ParamWord(0x19C), ParamWord(0x1A0)};
    roundStart.Fire(ctx);
}

// BattleMain::CheckKnockout 800A2958(work): non-zero (work +4 & 2) once the round has a knock-out.
void CheckKnockoutAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_BattleMain__CheckKnockout)(cpu);
    if (cpu->gpr[3] == 0) return;
    uint32_t winner = 0;
    Memory::TryRead32(work + 8, winner);
    Ko ctx{work, static_cast<int32_t>(winner), ParamWord(0x17C)};
    ko.Fire(ctx);
}

// The return addresses of BattlePause::Update's three calls (bl at 800A40B0, 800A40C8, 800A40EC).
const char* EndReason(uint32_t lr) {
    switch (lr) {
    case 0x800A40B4u: return "main_menu";
    case 0x800A40CCu: return "fighter_select";
    case 0x800A40F0u: return "forfeit";
    default: return "finished";
    }
}

// Battle::SetBattleOver 800501D4(): acts only while the battle work's flags +0 & 0x70000000 are clear.
void SetBattleOverAdapter(CpuContext* cpu) {
    uint32_t workPtr = 0, flags = 0;
    const bool first = Memory::TryRead32(kBattleWorkPtr, workPtr) && workPtr != 0 &&
                       Memory::TryRead32(workPtr, flags) && (flags & 0x70000000u) == 0;
    const uint32_t lr = cpu->lr;
    Sites::Base(site::game_Battle__SetBattleOver)(cpu);
    if (!first) return;
    End ctx{EndReason(lr), ParamWord(0x17C), ParamWord(0x19C), ParamWord(0x1A0)};
    end.Fire(ctx);
}

// --- script bindings ------------------------------------------------------------------------------------------------

int32_t CpRead16(uint32_t cp, uint32_t offset) {
    if (cp == 0 || !Memory::Contains(cp + offset, 2)) return -1;
    return static_cast<int16_t>(Memory::Read16(cp + offset));
}

bindings::Record PlayerRecord(const Player& p) {
    return bindings::Record{
        {{"character", p.character}, {"support", p.support}, {"costume", p.costume}, {"cpu", p.cpu}}};
}

void BindScripts() {
    namespace b = bindings;
    // A clock word of the parameter block, and a halfword of the fighter's CHARAPARAM (-1 without one).
    auto clockField = [](const char* name, uint32_t offset) {
        return b::Computed<Tick>(name, b::ValueType::Number,
                                 [offset](const Tick&) -> b::Value { return double(ParamFloat(offset)); });
    };
    auto cpField = [](const char* name, uint32_t offset, bool isSigned) {
        return b::Computed<Damage>(name, b::ValueType::Integer, [offset, isSigned](const Damage& c) -> b::Value {
            if (c.cp == 0 || !Memory::Contains(c.cp + offset, 2)) return int64_t(-1);
            return isSigned ? int64_t(CpRead16(c.cp, offset)) : int64_t(Memory::Read16(c.cp + offset));
        });
    };
    b::Register(b::Event(tick, {clockField("remaining", 0x194), clockField("elapsed", 0x198)}));
    b::Register(b::Phased(damage, {cpField("player", 0x132, false), cpField("max_hp", 0x120, true),
                                   cpField("hp_taken", 0x122, true),
                                   b::Writable("amount", &Damage::amount, -32768, 32767)}));
    b::Register(b::Phased(clock, {b::Writable("clock", &Clock::clock)}));
    b::Register(b::Event(start, {
        b::ReadOnly("type", &Start::type),
        b::ReadOnly("stage", &Start::stage),
        b::ReadOnly("adventure", &Start::adventure),
        b::ReadOnly("wins_needed", &Start::winsNeeded),
        b::Computed<Start>("p1", b::ValueType::Record, [](const Start& c) -> b::Value { return PlayerRecord(c.p1); }),
        b::Computed<Start>("p2", b::ValueType::Record, [](const Start& c) -> b::Value { return PlayerRecord(c.p2); }),
    }));
    b::Register(b::Event(roundStart, {b::ReadOnly("round", &Round::round), b::ReadOnly("p1_wins", &Round::p1Wins),
                                      b::ReadOnly("p2_wins", &Round::p2Wins)}));
    b::Register(b::Event(ko, {b::ReadOnly("round", &Ko::round), b::ReadOnly("winner", &Ko::winner)}));
    b::Register(b::Event(end, {b::ReadOnly("reason", &End::reason), b::ReadOnly("round", &End::round),
                               b::ReadOnly("p1_wins", &End::p1Wins), b::ReadOnly("p2_wins", &End::p2Wins)}));
}

}  // namespace

void SubscribeBattleProbe() {
    const char* probe = std::getenv("OPGA_TEST_BATTLE_PROBE");
    if (probe == nullptr || probe[0] != '1') return;
    const OwnerId owner = HookHub::RegisterOwner("runtime:battle-probe", Tier::Runtime);
    auto line = [](const std::string& text) {
        std::fprintf(stderr, "[mods] battle probe %s\n", text.c_str());
        std::fflush(stderr);
    };
    // The after half runs last (after halves run in reverse chain order): `amount` is what the game was given.
    damage.Subscribe(owner, nullptr, [line](Damage& c) {
        if (c.cp == 0 || !Memory::Contains(c.cp + 0x120, 0x14)) return;
        line("damage P" + std::to_string(Memory::Read16(c.cp + 0x132) + 1) + " amount " + std::to_string(c.vanilla) +
             " applied " + std::to_string(c.amount) + " hp_taken " + std::to_string(CpRead16(c.cp, 0x122)) + "/" +
             std::to_string(CpRead16(c.cp, 0x120)));
    });
    start.Subscribe(owner, [line](Start& c) {
        line("battle.start type " + std::to_string(c.type) + " stage " + std::to_string(c.stage) + " p1 character " +
             std::to_string(c.p1.character) + " cpu " + std::to_string(c.p1.cpu) + " p2 character " +
             std::to_string(c.p2.character) + " cpu " + std::to_string(c.p2.cpu));
    });
    roundStart.Subscribe(owner, [line](Round& c) {
        line("battle.round_start round " + std::to_string(c.round) + " mode " + std::to_string(c.mode) + " wins " +
             std::to_string(c.p1Wins) + "-" + std::to_string(c.p2Wins));
    });
    ko.Subscribe(owner, [line](Ko& c) {
        line("battle.ko round " + std::to_string(c.round) + " winner " + std::to_string(c.winner));
    });
    end.Subscribe(owner, [line](End& c) {
        line("battle.end reason " + c.reason + " round " + std::to_string(c.round) + " wins " + std::to_string(c.p1Wins) +
             "-" + std::to_string(c.p2Wins));
    });
    // The runtime tier filters first: these see the game's values (and return them unchanged).
    ai::level.Subscribe(owner, [line](ai::Level& c, int32_t level) {
        static int32_t last[2] = {-1, -1};
        if (c.player < 2 && last[c.player] != level) {
            last[c.player] = level;
            line("ai.level P" + std::to_string(c.player + 1) + " level " + std::to_string(level) + " (word " +
                 std::to_string(c.word) + ")");
        }
        return level;
    });
    stage::music.Subscribe(owner, [line](stage::Music& c, uint32_t track) {
        char text[96];
        std::snprintf(text, sizeof(text), "stage.music track 0x%04X type %d stage %d", track, c.type, c.stage);
        line(text);
        return track;
    });
}

}  // namespace mods::points::battle

void mods::points::BindBattle() {
    HookHub::BindSite(site::game_BattleMain__Update, &battle::UpdateAdapter, "battle.tick@800A2EBC", {&battle::tick});
    HookHub::BindSite(site::game_CharaParam__ChangeHp, &battle::ChangeHpAdapter, "battle.damage@80092F88", {&battle::damage});
    HookHub::BindSite(site::game_HitContMan__ResolveHitResult, &battle::ResolveHitResultAdapter,
                      "battle.hit_result@800543A0", {&battle::hitResult});
    HookHub::BindSite(site::game_BattleMain__UpdateTimer, &battle::UpdateTimerAdapter, "battle.clock@800A2C38", {&battle::clock});
    HookHub::BindSite(site::game_Battle__Create, &battle::CreateBattleAdapter, "battle.start@800522C0", {&battle::start});
    HookHub::BindSite(site::game_BattleMain__Create, &battle::CreateRoundAdapter, "battle.round_start@800A3D00",
                      {&battle::roundStart});
    HookHub::BindSite(site::game_BattleMain__CheckKnockout, &battle::CheckKnockoutAdapter, "battle.ko@800A2958", {&battle::ko});
    HookHub::BindSite(site::game_Battle__SetBattleOver, &battle::SetBattleOverAdapter, "battle.end@800501D4", {&battle::end});
    battle::BindScripts();
}
