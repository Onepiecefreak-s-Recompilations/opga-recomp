// The runtime lists of the All Support list (mods/support_pages.h): pure, unit-tested by opga_support_pages_tests.
#include "mods/support_pages.h"

#include <algorithm>

namespace mods::support_pages {

uint32_t ListCount(const std::vector<Entry>& entries) {
    uint32_t most = 0;
    for (uint32_t g = 0; g < kPages; ++g) {
        const auto n = static_cast<uint32_t>(std::count_if(entries.begin(), entries.end(), [g](const Entry& e) { return e.group == g; }));
        most = std::max(most, n);
    }
    return (most + kCellsPerPage - 1) / kCellsPerPage;
}

std::vector<std::vector<Cell>> List(const std::vector<Entry>& entries, uint32_t list) {
    std::vector<std::vector<Cell>> pages(kPages);
    if (list == 0) return pages;
    for (uint32_t g = 0; g < kPages; ++g) {
        // As BuildTypePages lists a page: the open supports in order, then the closed ones as 0x37.
        std::vector<Cell> sequence;
        for (const Entry& e : entries) {
            if (e.group == g && e.open) sequence.push_back({e.id, 1});
        }
        for (const Entry& e : entries) {
            if (e.group == g && !e.open) sequence.push_back({kClosed, 3});
        }
        const size_t first = static_cast<size_t>(list - 1) * kCellsPerPage;
        for (size_t i = first; i < sequence.size() && i < first + kCellsPerPage; ++i) pages[g].push_back(sequence[i]);
    }
    return pages;
}

uint32_t NextList(uint32_t list, uint32_t lists) { return lists == 0 || list >= lists ? 0 : list + 1; }

uint32_t FirstFilledPage(const std::vector<std::vector<Cell>>& pages, uint32_t page) {
    for (uint32_t k = 0; k < kPages; ++k) {
        const uint32_t g = (page + k) % kPages;
        if (g < pages.size() && !pages[g].empty()) return g;
    }
    return page;
}

}  // namespace mods::support_pages
