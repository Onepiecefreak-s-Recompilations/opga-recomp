// aurora's InterpolationLoadControl: the game's own frame rate must win over inserted pictures.
#include "gx/interpolation_load_control.hpp"

#include <cstdio>

using aurora::gx::InterpolationLoadControl;

static int g_failures = 0;
static void Check(bool ok, const char* what) {
    if (!ok) { ++g_failures; std::fprintf(stderr, "FAILED: %s\n", what); }
}

// A GPU on which a frame with inserted pictures is late and the frame after it (sealed without them) is on time: half of
// the frames are late, 40 game frames per second or fewer.
static void OverloadedGpuGivesUpAndRarelyRetries() {
    InterpolationLoadControl control;
    control.reset(1);
    uint32_t late = 0, retries = 0;
    bool previousLate = false;
    for (int frame = 0; frame < 60 * 600; ++frame) {
        const bool isLate = control.target() > 0 && !previousLate;
        previousLate = isLate;
        late += isLate;
        retries += control.report(!isLate) > 0;
        if (frame == 60) Check(control.target() == 0, "insertion stops within the first second");
    }
    Check(retries >= 3 && retries <= 7, "ten minutes: only a few retries");
    Check(late <= 6 * 8, "ten minutes: under 50 late frames");
}

static void CapableGpuKeepsInsertion() {
    InterpolationLoadControl control;
    control.reset(2);
    for (int frame = 0; frame < 60 * 600; ++frame) control.report(frame % 30 != 0);  // two late frames a second
    Check(control.target() == 2, "a late frame now and then changes nothing");
}

static void OneHeavySceneRecovers() {
    InterpolationLoadControl control;
    control.reset(2);
    for (int frame = 0; frame < 120; ++frame) control.report(frame % 2 == 0);
    Check(control.target() == 0, "a heavy scene removes both levels");
    for (int frame = 0; frame < 60 * 30; ++frame) control.report(true);
    Check(control.target() == 2, "both levels are back within 30 seconds of a light scene");
}

// The settings menu reports a pick even when it is the setting already active.
static void PickingTheSameSettingKeepsTheControlWorking() {
    InterpolationLoadControl control;
    for (int frame = 0; frame < 120; ++frame) control.update(1, frame % 2 == 0);
    Check(control.target() == 0, "overload removes the picture");
    control.request_reset();
    control.update(1, true);
    Check(control.target() == 1, "a pick starts over at the full count");
    for (int frame = 0; frame < 60; ++frame) control.update(1, frame % 2 == 0);
    Check(control.target() == 0, "and overload removes the picture again");
    control.update(2, true);
    Check(control.target() == 2, "another setting starts at its own count");
    control.update(0, true);
    Check(control.target() == 0, "off removes all");
}

static void OffStaysOff() {
    InterpolationLoadControl control;
    control.reset(0);
    for (int frame = 0; frame < 60 * 60; ++frame) Check(control.report(frame % 2 == 0) == 0, "off never changes");
}

int main() {
    OverloadedGpuGivesUpAndRarelyRetries();
    CapableGpuKeepsInsertion();
    OneHeavySceneRecovers();
    PickingTheSameSettingKeepsTheControlWorking();
    OffStaysOff();
    if (g_failures == 0) std::puts("interpolation load control: all checks passed");
    return g_failures == 0 ? 0 : 1;
}
