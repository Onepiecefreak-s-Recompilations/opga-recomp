// Bundled mod quick-start: the quicker start ([mods.quick-start] auto_load_save, skip_logos and skip_opening_movie in
// Config.toml, all on by default; opga-recomp issue #3). None of it is in the game. With all three off, or the mod
// turned off ([mods] disabled, --disable-mod quick-start), the start is the game's own: autoload, logos, opening movie, title.
//
// auto_load_save: the boot load without its window, and a new save when there is none.
//   The autoload scene (KSAutoLoad) starts the card task in mode 2: MemoryCard::Create 8007C488, called only at
//   8016EA04 in KSAutoLoad::StateStartCardLoad 8016E9EC. MemoryCard::UpdateFlow 8007BB60 runs it each frame. For slot
//   A it calls ConfirmMessage::SetHidden(window, 0) and sets the text whenever the flow's text index (flow block
//   0x803F7CC0 +8) is above 1. ConfirmMessage::Draw 801D5D10 draws nothing while window work +0x74 is non-zero, and
//   +0x74 is read nowhere else: the window's own update, its state machine and its timers run the same way hidden.
//   So after the original update this sets +0x74 again and takes the input away from the hidden window (+0x44 = 2).
//
//   Answers are given the way UpdateFlow passes the player's: flow +0x14 = answer (1 YES / A, 0 NO) and +0x10 =
//   answered, written before the original runs. MemCardFlow::Update 802E6480 clears both after every step, so an
//   answer is used once. The step functions reset +0x14 on the first frame of a new text (when +8 differs from the
//   last text +0xC), so an answer is only given once +8 == +0xC, and only while the card is in the state the text
//   belongs to (else the step's error code swaps the text first).
//
//   Boot load (mode 2, flow kind 3), texts handled without the window:
//     2 "Checking", 3 "Loading", 4 "Loaded game data." (ended at once through its own timeout: +0xCC = 0x5DD)
//     0xF "no game data, cancel load?" YES, then 5 "Cancelled" A: the flow ends without data
//     0x2A "the file is corrupted, delete it?" YES, 0x2B "Deleting", then 0x2C "Deleted" A: ends without data
//   Every other text (no card, wrong device, I/O error, broken card / format, no free space, read error, a failed
//   delete, "other error") and kHiddenFrameLimit frames without an end latch the window visible for the rest of the
//   task, and the player answers as usual.
//
//   When the boot load ended without data after 0xF or 0x2C, the mod asks for card.follow_up in mode 3, the game's own
//   auto save (flow kind 6): KSAutoLoad::StateFinish 8016E938 starts that task one frame after the first task was
//   killed and points the autoload back at KSAutoLoad::StateWaitCardTask 8016E984 so it waits for that task too; then
//   StateFinish runs as usual (PrjRecord::RefreshCompareCopy 800761E8, result 0). Mode 3 saves the current record,
//   record 0, which holds the defaults that PrjRoot::Create 80072B38 (cold boot) or PrjRoot::StartManager 800728B4
//   (soft reset) wrote: the same game a player gets by answering "start without data" and saving from the menu. Its
//   texts handled without the window: 2 "Checking", 0x14 "OK to save?" YES, 0x10 "Saving", 0x11 "Saved game data." A.
//   Any other text (0x28 card changed, 0x27 no space, 0x13 failed, ...) latches the window visible.
//
// skip_logos / skip_opening_movie: PrjRoot::UpdateSceneManager 8006D934(rootWork, child, result, data) queues the next
//   scene when a child ends. In the menu branch (child +0xA == 0x40, jump table 0x8033B9D4) result 0 (sent only by
//   KSAutoLoad::Destroy 8016EAA4) queues (3, 1) the logos, result 1 (KSLogo::Destroy 8017AE60) (3, 2) the opening
//   movie, result 3 (the movie's destroy) (3, 5) the title. Each case writes the ring entry and starts the next scene,
//   reading nothing else of the child or the result data, and the movie scene sets up and frees only its own Sofdec
//   player. So the autoload's result 0 is passed on as 1 (logos skipped) or 3 (both skipped), and the logos' result
//   1 as 3 (movie skipped). The title's own replay of the movie after 30 s (result 2) is left alone.
//   The logo scene ends with the clear colour (0, 0, 0, 0) (KSLogo::StateHoldSofdecLogo 8017A5D8 and its per-frame
//   VideoSys::SetClearColor 8025A0E8); when the logos are skipped this sets the same (gfx.clear_color).
//
// Hook points: scene.result, card.task.start, card.task.update, the action card.follow_up, gfx.clear_color. The card
// points are shared with adventure-autosave; each mod handles only the tasks it adopted.
//
// Addresses: projects/opga/MAP.txt; work offsets read in Ghidra project opga (vault entities/memory-card-dialogs.md
// and entities/boot-and-title.md). OPGA_TRACE_QUICK_START=1 logs every text, step and card state the flows pass.
#include "memory.h"
#include "mods/bundled.h"
#include "mods/points/card.h"
#include "mods/points/gfx.h"
#include "mods/points/scene.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdlib>

// Its own namespace: the runtime's unity build may put two bundled mods into one translation unit.
namespace bundled_quick_start {
namespace {

namespace card = mods::points::card;
namespace gfx = mods::points::gfx;
namespace scene = mods::points::scene;

// MemoryCard work (MemoryCard::Create)
constexpr uint32_t kCardMode = 0x04;     // 2 boot load, 3 auto save
constexpr uint32_t kCardWindow = 0x10;   // ConfirmMessage task
constexpr uint32_t kCardSlot = 0x14;     // boot load: 0 = slot A pass, then 1 and 2 hand the data to records 0 and 1
// ConfirmMessage task +0x14 = window work
constexpr uint32_t kTaskWork = 0x14;
constexpr uint32_t kWindowInputMode = 0x44;  // 0 YES / NO, 1 A only, 2 none
constexpr uint32_t kWindowHidden = 0x74;
// Flow block of the card tasks
constexpr uint32_t kFlow = 0x803F7CC0;
constexpr uint32_t kFlowKind = kFlow + 0x00;      // 3 boot load, 6 auto save
constexpr uint32_t kFlowStep = kFlow + 0x04;
constexpr uint32_t kFlowText = kFlow + 0x08;
constexpr uint32_t kFlowLastText = kFlow + 0x0C;  // the text the step function last saw
constexpr uint32_t kFlowAnswered = kFlow + 0x10;
constexpr uint32_t kFlowAnswer = kFlow + 0x14;    // 1 YES (or A), 0 NO
constexpr uint32_t kFlowTextMs = kFlow + 0xCC;    // milliseconds a success text has been shown
constexpr uint32_t kSuccessTimeoutMs = 0x5DD;     // StepBootLoad 802E4DF8 ends text 4 from this value on
// CARD state of slot A as MemCard::GetCardState 802E42A0 reads it
constexpr uint32_t kSlotABusy = 0x803EDA40;
constexpr uint32_t kSlotAResult = 0x803EDA50;
constexpr int32_t kCardNoFile = -4;

constexpr uint32_t kBootKind = 3, kSaveKind = 6;
constexpr uint32_t kBootMode = 2, kSaveMode = 3;
constexpr uint32_t kHiddenFrameLimit = 600;  // 10 s: a step that takes longer shows the window

constexpr uint32_t kMenuBranch = 0x40;  // child task +0xA of the menu scenes
constexpr uint32_t kAutoloadDone = 0, kLogosDone = 1, kMovieDone = 3;

bool AutoLoadEnabled() {
    static const bool enabled = RuntimeConfigFile::AutoLoadSave();
    return enabled;
}

bool Trace() {
    static const bool on = [] { const char* v = std::getenv("OPGA_TRACE_QUICK_START"); return v && v[0] == '1'; }();
    return on;
}

enum class Answer { None, Quiet, Yes };
enum class CardState { Busy, Ready, NoFile, Other };

struct AutoText {
    uint32_t text;
    uint32_t step;  // 0 = any
    Answer answer;
    bool noFileOk;  // may be answered while the card reports "no file" (the text belongs to that state)
};

// Boot load (StepBootLoad 802E4DF8)
constexpr AutoText kBootTexts[] = {
    {2, 0, Answer::Quiet, true}, {3, 0, Answer::Quiet, false}, {4, 0, Answer::Quiet, false},
    {0xF, 0xD, Answer::Yes, true}, {5, 0xE, Answer::Yes, true},
    {0x2A, 9, Answer::Yes, false}, {0x2B, 10, Answer::Quiet, false}, {0x2C, 0xC, Answer::Yes, false},
};
// Auto save (StepAutoSave 802E48CC)
constexpr AutoText kSaveTexts[] = {
    {2, 0, Answer::Quiet, true}, {0x14, 5, Answer::Yes, true}, {0x10, 6, Answer::Quiet, false},
    {0x11, 0xB, Answer::Yes, false},
};

struct CardRun {
    bool active = false;   // ours and not latched visible
    uint32_t kind = 0;     // kBootKind or kSaveKind
    uint32_t hiddenFrames = 0;
    bool startedWithout = false;  // boot: the flow took the "start without data" way (0xF or 0x2C answered)
    uint32_t lastLogged = ~0u;
};
CardRun g_run;
bool g_ours = false;  // this frame's card.task.update is for our task (before half -> after half)

CardState SlotAState() {
    if (Memory::Read32(kSlotABusy) != 0) return CardState::Busy;
    const int32_t result = static_cast<int32_t>(Memory::Read32(kSlotAResult));
    if (result == 0) return CardState::Ready;
    return result == kCardNoFile ? CardState::NoFile : CardState::Other;
}

const AutoText* FindText(uint32_t kind, uint32_t text) {
    if (kind == kBootKind) {
        for (const AutoText& t : kBootTexts) if (t.text == text) return &t;
    } else {
        for (const AutoText& t : kSaveTexts) if (t.text == text) return &t;
    }
    return nullptr;
}

const char* KindName(uint32_t kind) { return kind == kBootKind ? "boot load" : "new save"; }

void ShowWindow(const char* why, uint32_t text) {
    if (!g_run.active) return;
    g_run.active = false;
    card::CancelFollowUp();
    RT_LOGF(RT_TAG_HLE, "quick start: %s: memory-card window shown (%s, text 0x%X)\n", KindName(g_run.kind), why, text);
}

void HideWindow(uint32_t work) {
    const uint32_t task = Memory::Read32(work + kCardWindow);
    const uint32_t window = task != 0 ? Memory::Read32(task + kTaskWork) : 0;
    if (window == 0) return;
    Memory::Write32(window + kWindowHidden, 1);
    Memory::Write32(window + kWindowInputMode, 2);
}

// card.task.start: MemoryCard::Create 8007C488(mode) returned.
void OnTaskStart(card::TaskStart& start) {
    if (start.mode == kBootMode && AutoLoadEnabled()) {
        g_run = CardRun{true, kBootKind};
        card::CancelFollowUp();
        RT_LOG(RT_TAG_HLE) << "quick start: boot load without the memory-card window" << std::endl;
    } else if (start.mode == kSaveMode && start.followUp) {
        g_run = CardRun{true, kSaveKind};
        RT_LOG(RT_TAG_HLE) << "quick start: creating a new save without the memory-card window" << std::endl;
    } else {
        // Any other card task (the game's own auto saves are mode 3 too): not ours.
        g_run.active = false;
    }
}

// card.task.update, before MemoryCard::UpdateFlow 8007BB60(work): the answers.
void BeforeTaskUpdate(card::TaskUpdate& update) {
    const uint32_t work = update.work;
    const uint32_t mode = work != 0 ? Memory::Read32(work + kCardMode) : 0;
    g_ours = g_run.active && work != 0 && Memory::Read32(kFlowKind) == g_run.kind &&
             (g_run.kind == kBootKind ? mode == kBootMode && Memory::Read32(work + kCardSlot) == 0 : mode == kSaveMode);
    if (!g_ours) return;
    const uint32_t text = Memory::Read32(kFlowText), step = Memory::Read32(kFlowStep);
    const CardState state = SlotAState();
    if (Trace() && (text | step << 8 | static_cast<uint32_t>(state) << 16) != g_run.lastLogged) {
        g_run.lastLogged = text | step << 8 | static_cast<uint32_t>(state) << 16;
        RT_LOGF(RT_TAG_HLE, "quick start: %s text 0x%X step 0x%X last 0x%X card %d result %d\n", KindName(g_run.kind),
                text, step, Memory::Read32(kFlowLastText), static_cast<int>(state),
                static_cast<int32_t>(Memory::Read32(kSlotAResult)));
    }
    const AutoText* entry = FindText(g_run.kind, text);
    if (entry && entry->answer == Answer::Yes && (entry->step == 0 || entry->step == step) &&
        Memory::Read32(kFlowLastText) == text &&
        (state == CardState::Ready || (state == CardState::NoFile && entry->noFileOk))) {
        Memory::Write32(kFlowAnswer, 1);
        Memory::Write32(kFlowAnswered, 1);
        if (g_run.kind == kBootKind && (text == 5 || text == 0x2C)) g_run.startedWithout = true;
    }
    if (g_run.kind == kBootKind && text == 4 && step == 0xB && Memory::Read32(kFlowTextMs) < kSuccessTimeoutMs) {
        Memory::Write32(kFlowTextMs, kSuccessTimeoutMs);  // "Loaded game data." ends this frame, as by its timeout
    }
}

// card.task.update, after the step: the window stays hidden, or shows for good.
void AfterTaskUpdate(card::TaskUpdate& update) {
    const bool ours = g_ours;
    g_ours = false;
    if (!ours || Memory::Read32(kFlowKind) != g_run.kind) return;
    const uint32_t text = Memory::Read32(kFlowText);
    if (text <= 1) {  // finished: 0 without data, 1 with
        if (g_run.kind == kBootKind && text == 0 && g_run.startedWithout && !card::FollowUpPending()) {
            card::FollowUp(kSaveMode, "quick start");
            RT_LOG(RT_TAG_HLE) << "quick start: boot load ended without a save; a new one follows" << std::endl;
        }
        if (g_run.kind == kSaveKind && text == 1 && g_run.hiddenFrames != ~0u) {
            g_run.hiddenFrames = ~0u;
            RT_LOG(RT_TAG_HLE) << "quick start: new save written" << std::endl;
        }
    } else if (!FindText(g_run.kind, text)) {
        return ShowWindow("the card needs an answer", text);
    } else if (++g_run.hiddenFrames > kHiddenFrameLimit) {
        return ShowWindow("the card takes too long", text);
    }
    HideWindow(update.work);
}

// scene.result: the autoload's and the logos' results passed on past the scenes that are skipped.
void BeforeSceneResult(scene::Result& end) {
    static const bool skipLogos = RuntimeConfigFile::SkipLogos();
    static const bool skipMovie = RuntimeConfigFile::SkipOpeningMovie();
    if (end.child == 0 || end.branch != kMenuBranch) return;
    if (end.result == kAutoloadDone && skipLogos) {
        gfx::SetClearColor(*end.cpu, 0);  // GXColor (0, 0, 0, 0), the logo scene's last clear colour
        end.result = skipMovie ? kMovieDone : kLogosDone;
        RT_LOG(RT_TAG_HLE) << "quick start: logos skipped" << (skipMovie ? ", opening movie skipped" : "") << std::endl;
    } else if (end.result == kLogosDone && skipMovie) {
        end.result = kMovieDone;
        RT_LOG(RT_TAG_HLE) << "quick start: opening movie skipped" << std::endl;
    }
}

void Subscribe(mods::OwnerId owner) {
    card::taskStart.Subscribe(owner, &OnTaskStart);
    card::taskUpdate.Subscribe(owner, &BeforeTaskUpdate, &AfterTaskUpdate);
    scene::result.Subscribe(owner, &BeforeSceneResult, nullptr);
}

// The options of F10 > Mods (read once, at the start).
const mods::BundledModOption kOptions[] = {
    {"auto_load_save", "Load the save without the card windows", mods::BundledOptionType::Bool, true,
     "Loads the save at power-on without the memory-card windows; with no save, or a corrupt one, makes a new save."},
    {"skip_logos", "Skip the logos", mods::BundledOptionType::Bool, true,
     "Leaves out the Bandai Namco, Ganbarion and CRI logos at power-on."},
    {"skip_opening_movie", "Skip the opening movie", mods::BundledOptionType::Bool, true,
     "Leaves out the opening movie at power-on (the title screen still plays it when left alone)."},
};

}  // namespace
}  // namespace bundled_quick_start

OPGA_BUNDLED_MOD_WITH_OPTIONS("quick-start", "Quick start", bundled_quick_start::Subscribe, bundled_quick_start::kOptions);
