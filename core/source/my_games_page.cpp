#include "my_games_page.hpp"

#ifdef RB_PSP
#include "own_games.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

constexpr MySort sorts[] = {MySort::Played, MySort::Name, MySort::Console};
constexpr const char any[] = "Any";

}  // namespace

MyFilterPage::MyFilterPage(std::string list, bool favourites, MyView now, std::vector<std::string> consoles, std::function<void(Values)> open,
                           std::function<void(MyView)> use)
    : before_(now), now_(std::move(now)), consoles_(std::move(consoles)), open_(std::move(open)), use_(std::move(use)) {
    page_.title = "Sort and filter";
    page_.detail = std::move(list);
    what_ = {What::Sort, What::Console, What::Favourites, What::NotInRomm, What::Clear};
    if (!favourites) std::erase(what_, What::Favourites);
    this->list();
}

void MyFilterPage::list() {
    const auto row = [&](What what) -> Row {
        switch (what) {
            case What::Sort: return {.text = "Sort by", .detail = my_sort_text(now_.sort), .opens = true};
            case What::Console: return {.text = "Console", .detail = now_.filter.console.empty() ? any : now_.filter.console, .opens = true};
            case What::Favourites: return {.text = "Favourites", .detail = now_.filter.favourites ? "Yes" : any};
            case What::NotInRomm: return {.text = notInRommText, .detail = now_.filter.notInRomm ? "Yes" : any};
            case What::Clear: break;
        }
        return {.text = "Clear filters"};
    };
    std::vector<Row> rows;
    for (const What what : what_) rows.push_back(row(what));
    set_rows(page_, std::move(rows));
}

MyFilterPage::Values MyFilterPage::values(What what) const {
    if (what == What::Sort) {
        Values result{what, "Sort by", {}, 0};
        for (const MySort sort : sorts) {
            if (sort == now_.sort) result.chosen = result.names.size();
            result.names.push_back(my_sort_text(sort));
        }
        return result;
    }
    Values result{what, "Console", {any}, 0};
    result.names.insert(result.names.end(), consoles_.begin(), consoles_.end());
    if (now_.filter.console.empty()) return result;
    // The last game of the one that is on can be gone since.
    const auto found = std::find(result.names.begin() + 1, result.names.end(), now_.filter.console);
    result.chosen = static_cast<size_t>(found - result.names.begin());
    if (found == result.names.end()) result.names.push_back(now_.filter.console);
    return result;
}

void MyFilterPage::picked(const Values& all, size_t place) {
    if (place >= all.names.size()) return;
    if (all.what == What::Sort) now_.sort = sorts[place];
    else now_.filter.console = place == 0 ? "" : all.names[place];
    list();
}

OwnPage::Keys MyFilterPage::keys() const {
    const bool opens = what() == What::Sort || what() == What::Console;
    return {{Key::Ok, what() == What::Clear ? "Clear" : opens ? "Choose" : "Change"},
            {Key::Back, now_ == before_ ? "Back" : "Show the games"}};
}

OwnPage::Action MyFilterPage::press(Key key) {
    if (key != Key::Ok) return {};
    switch (what()) {
        case What::Favourites: now_.filter.favourites = !now_.filter.favourites; break;
        case What::NotInRomm: now_.filter.notInRomm = !now_.filter.notInRomm; break;
        case What::Clear: now_.filter = {}; break;
        default: return [open = open_, all = values(what())] { open(all); };
    }
    list();
    return {};
}

OwnPage::Action MyFilterPage::leave() {
    if (now_ == before_) return {};
    return [use = use_, now = now_] { use(now); };
}

}  // namespace rb
#endif
