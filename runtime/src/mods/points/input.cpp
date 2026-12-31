// Group input (mods/points/input.h): input.pad_read, fired by the PADRead HLE; no guest site.
#include "mods/points/input.h"

namespace mods::points::input {

EventPoint<PadRead> padRead("input.pad_read");

void FirePadRead() {
    if (!HookHub::Frozen() || !padRead.HasSubscribers()) return;
    PadRead read;
    padRead.Fire(read);
}

}  // namespace mods::points::input
