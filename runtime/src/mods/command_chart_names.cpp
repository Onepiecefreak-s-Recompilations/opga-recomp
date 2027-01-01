// The Command Chart's names (mods/command_chart.h), the pure part: keys, the name list, the scaled size.
#include "mods/command_chart.h"

#include <cmath>

namespace mods::command_chart {

std::string NameKey(std::string_view fighter, int index) {
    return "chart." + std::string(fighter) + "." + std::to_string(index);
}

std::string FighterName(std::string_view stringId) {
    const size_t colon = stringId.rfind(':');
    return std::string(colon == std::string_view::npos ? stringId : stringId.substr(colon + 1));
}

std::vector<Name> CollectNames(std::string_view fighter, const std::function<std::optional<std::string>(const std::string&)>& get) {
    std::vector<Name> names;
    for (int index = 0; index < kNames; ++index) {
        const std::string key = NameKey(fighter, index);
        if (const std::optional<std::string> text = get(key)) names.push_back({index, key, *text});
    }
    return names;
}

Size ChartSize(int width, int height) {
    if (width <= 0 || height <= 0) return {};
    const double scaled = std::floor(static_cast<double>(width) * kChartHeight / height + 0.5);
    return {static_cast<uint16_t>(scaled < 1 ? 1 : scaled), static_cast<uint16_t>(kChartHeight)};
}

std::string IndexList(const std::vector<int>& indexes) {
    std::string out;
    for (size_t i = 0; i < indexes.size();) {
        size_t j = i;
        while (j + 1 < indexes.size() && indexes[j + 1] == indexes[j] + 1) ++j;
        if (!out.empty()) out += ", ";
        out += std::to_string(indexes[i]);
        if (j > i) out += "-" + std::to_string(indexes[j]);
        i = j + 1;
    }
    return out;
}

}  // namespace mods::command_chart
