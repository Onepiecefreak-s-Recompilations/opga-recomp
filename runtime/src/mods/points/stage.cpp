// Group stage (mods/points/stage.h): stage.music on Battle::StartStageBgm 8004E428 and BattleSound::PlayStream
// 800A7364, and its script binding.
#include "mods/points/stage.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

OPGA_SITE(game_Battle__StartStageBgm)      // 8004E428
OPGA_SITE(game_BattleSound__PlayStream)    // 800A7364

namespace mods::points::stage {

FilterPoint<Music, uint32_t> music("stage.music");

namespace {

// While StartStageBgm runs (game fiber only).
bool g_inStageBgm = false;

CueResolver& Resolver() {
    static CueResolver resolver;
    return resolver;
}

int32_t ParamWord(uint32_t offset) {
    uint32_t params = 0, value = 0;
    if (!Memory::TryRead32(0x803F85A0u, params) || params == 0 || !Memory::TryRead32(params + offset, value)) return -1;
    return static_cast<int32_t>(value);
}

void StartStageBgmAdapter(CpuContext* cpu) {
    const bool outer = g_inStageBgm;
    g_inStageBgm = true;
    Sites::Base(site::game_Battle__StartStageBgm)(cpu);
    g_inStageBgm = outer;
}

// BattleSound::PlayStream(entry, track): inside StartStageBgm, r4 is the stage's track.
void PlayStreamAdapter(CpuContext* cpu) {
    if (g_inStageBgm) {
        Music ctx{ParamWord(0x4), ParamWord(0x10)};
        const uint32_t track = cpu->gpr[4] & 0xFFFFu;
        cpu->gpr[4] = music.Apply(ctx, track) & 0xFFFFu;
    }
    Sites::Base(site::game_BattleSound__PlayStream)(cpu);
}

void BindScripts() {
    namespace b = ::mods::scripts::bindings;
    b::Binding binding = b::Filter(music, {b::ReadOnly("type", &Music::type), b::ReadOnly("stage", &Music::stage)});
    binding.check = b::IntegerRange(0x8000, 0x9FFF, "a stream id of oga_bgm.afs (0x8000-0x9FFF)");
    // A cue id (phase 3 step 10): the sound service's music stream of the cue.
    binding.fromString = [](const std::string& mod, const std::string& text, b::Value& out, std::string* why) {
        if (!Resolver()) {
            if (why) *why = "cue ids need the sound service";
            return false;
        }
        const std::optional<uint32_t> stream = Resolver()(mod, text, why);
        if (!stream) return false;
        out = static_cast<int64_t>(*stream);
        return true;
    };
    b::Register(std::move(binding));
}

}  // namespace

void SetCueResolver(CueResolver resolver) { Resolver() = std::move(resolver); }

namespace detail {
bool InStageBgmForTesting() { return g_inStageBgm; }
}  // namespace detail

}  // namespace mods::points::stage

void mods::points::BindStage() {
    HookHub::BindSite(site::game_Battle__StartStageBgm, &stage::StartStageBgmAdapter, "stage.music@8004E428",
                      {&stage::music});
    HookHub::BindSite(site::game_BattleSound__PlayStream, &stage::PlayStreamAdapter, "stage.music@800A7364",
                      {&stage::music});
    stage::BindScripts();
}
