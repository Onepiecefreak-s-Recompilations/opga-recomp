// The costume picker's window and draws (mods/costume_picker.h; docs/mod-system-phase6.md step 5): pure, so
// opga_costume_tests links it without the guest.
#include "mods/costume_picker.h"

#include <algorithm>

namespace mods::costume_picker {

Window Place(uint32_t size, uint32_t pos, const std::optional<Window>& previous) {
    Window window;
    window.size = size;
    window.rows = std::min(size, kRows);
    if (size == 0) return window;
    if (pos >= size) pos = 0;
    if (previous && previous->size == size && previous->rows == window.rows && pos >= previous->top &&
        pos < previous->top + previous->rows) {
        window.top = previous->top;
        return window;
    }
    window.top = pos < window.rows ? 0 : pos - (window.rows - 1);
    return window;
}

Step Move(const Window& window, uint32_t row, int direction) {
    Step step;
    step.top = window.top;
    if (window.rows == 0 || direction == 0) return step;
    if (direction > 0) {
        if (row + 1 < window.rows) return step;
        if (window.top + window.rows < window.size) {
            step.top = window.top + 1;
            step.scrolled = true;
        } else {
            step.top = 0;  // the base wraps the cursor to the first row: the list's start
        }
        return step;
    }
    if (row > 0) return step;
    if (window.top > 0) {
        step.top = window.top - 1;
        step.scrolled = true;
    } else {
        step.top = window.size - window.rows;  // the base wraps the cursor to the last row: the list's end
    }
    return step;
}

uint32_t Draw(uint32_t& seed, uint32_t count) {
    seed = seed * 0x41C64E6Du + 0x3039u;
    const uint32_t r = (seed >> 16) & 0x7FFFu;
    return count == 0 ? 0 : r % count;
}

std::optional<uint32_t> PortraitIndex(uint32_t costumeIndex) {
    if (costumeIndex < kRows) return std::nullopt;
    const uint32_t index = kPortraitBase + (costumeIndex - kRows);
    if (index >= 0xFF) return std::nullopt;
    return index;
}

Size LabelSize(uint32_t width, uint32_t height, uint32_t gameHeight) {
    if (width == 0 || height == 0 || gameHeight == 0) return {};
    const uint64_t scaled = (static_cast<uint64_t>(width) * gameHeight + height / 2) / height;
    return {static_cast<uint32_t>(std::clamp<uint64_t>(scaled, 1, kLabelMaxWidth)), gameHeight};
}

bool Differs(const std::vector<uint32_t>& offered, const std::vector<uint32_t>& vanilla) { return offered != vanilla; }

}  // namespace mods::costume_picker
