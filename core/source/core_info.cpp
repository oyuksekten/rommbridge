#include "core_info.hpp"

#ifdef RB_PSP
#include "text.hpp"

#include <algorithm>
#include <optional>

namespace rb {
namespace {

constexpr size_t readAtOnce = 4 << 10, largestInfo = 64 << 10;

// Of a line such as: corename = "gpSP". Null when it is another line. The value can have no quotes.
// One whose last quote is missing was cut off.
std::string* value_of(CoreInfo& info, std::string_view line, std::string_view& value) {
    const auto trim = [](std::string_view text) {
        const size_t start = text.find_first_not_of(" \t\r");
        return start == text.npos ? std::string_view() : text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
    };
    const auto [key, rest] = split(line, '=');
    if (!rest) return nullptr;
    value = trim(*rest);
    if (value.starts_with('"')) {
        const auto [inside, after] = split(value.substr(1), '"');
        if (!after) return nullptr;
        value = inside;
    }
    const std::string_view name = trim(key);
    return name == "corename" ? &info.name : name == "supported_extensions" ? &info.endings : name == "database" ? &info.databases : nullptr;
}

}  // namespace

CoreInfo read_core_info(std::string_view text) {
    CoreInfo info;
    std::optional<std::string_view> rest = text;
    while (rest) {
        const auto [line, others] = split(*rest, '\n');
        std::string_view value;
        if (std::string* const to = value_of(info, line, value)) *to = clean(value);
        rest = others;
    }
    info.endings = lower(info.endings);
    std::ranges::replace(info.endings, '|', ' ');
    return info;
}

const CoreInfo* CoreInfos::of(Files& files, const std::string& retroArch, const std::string& core) {
    const std::string path = retroArch + "/info/" + core + "_libretro.info";
    if (const auto known = read_.find(path); known != read_.end()) return &known->second;
    std::string text;
    for (size_t got = readAtOnce; got == readAtOnce && text.size() < largestInfo;) {
        const size_t before = text.size();
        text.resize(before + readAtOnce);
        if (files.read(path, before, text.data() + before, readAtOnce, got) != FileResult::Ok) return nullptr;
        text.resize(before + got);
        // What is wanted stands near the start. The last line can be cut off.
        const CoreInfo info = read_core_info(std::string_view(text).substr(0, text.rfind('\n') + 1));
        if (!info.name.empty() && !info.endings.empty() && !info.databases.empty()) break;
    }
    CoreInfo info = read_core_info(text);
    if (info.endings.empty()) return nullptr;
    return &read_.emplace(path, std::move(info)).first->second;
}

}  // namespace rb
#endif
