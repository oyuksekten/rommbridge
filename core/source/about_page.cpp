#include "about_page.hpp"

#ifdef RB_PSP
#include <algorithm>
#include <utility>

namespace rb {

AboutPage::AboutPage(const std::string& game, const RomAbout& about, const TextLines& lines) {
    page_.title = "About";
    page_.detail = game;
    page_.shown = linesShown;
    const std::pair<const char*, const std::string&> facts[] = {{"Year", about.year}, {"Genre", about.genres}, {"Players", about.players}, {"Company", about.companies}};
    for (const auto& [name, value] : facts) {
        std::string first = name;
        for (std::string& line : lines(value, true, mostLines)) page_.rows.push_back({.text = std::exchange(first, ""), .detail = std::move(line)});
    }
    if (about.text.empty()) return;
    if (!page_.rows.empty()) page_.rows.push_back({});
    for (std::string& line : lines(about.text, false, mostLines)) page_.rows.push_back({.text = std::move(line)});
}

OwnPage::Keys AboutPage::keys() const {
    if (page_.rows.size() <= page_.shown) return {};
    return {{Key::Next, "Page"}};
}

void AboutPage::move(int by) {
    const int last = static_cast<int>(page_.rows.size()) - static_cast<int>(page_.shown), page = static_cast<int>(page_.shown) - 1;
    const int step = by > 1 ? page : by < -1 ? -page : by;
    page_.first = page_.cursor = static_cast<size_t>(std::clamp(static_cast<int>(page_.first) + step, 0, std::max(last, 0)));
}

}  // namespace rb
#endif
