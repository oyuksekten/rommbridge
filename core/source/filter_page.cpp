#include "filter_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

using Here = GameFilter::Here;

constexpr const char any[] = "Any", loading[] = "Loading";
std::string shown(const std::string& value) { return value.empty() ? any : value; }

}  // namespace

FilterPage::FilterPage(std::string console, SortAndFilter now, std::function<void(Values)> open, std::function<void(SortAndFilter)> use)
    : before_(now), now_(std::move(now)), open_(std::move(open)), use_(std::move(use)) {
    page_.title = "Sort and filter";
    page_.detail = std::move(console);
    list();
}

void FilterPage::fill(RomValues values) {
    values_ = std::move(values);
    known_ = true;
    list();
}

// The cursor stays on what it was on.
void FilterPage::list() {
    std::vector<Row> rows;
    std::vector<What> what;
    const auto add = [&](What one, const char* text, std::string detail, bool opens = false) {
        rows.push_back({.text = text, .detail = std::move(detail), .opens = opens});
        what.push_back(one);
    };
    const auto add_values = [&](What one, const char* text, const std::string& value, const std::vector<std::string>& all) {
        if (known_ && all.empty() && value.empty()) return;
        add(one, text, !known_ && value.empty() ? loading : shown(value), known_);
    };
    const GameFilter& filter = now_.filter;
    add(What::Sort, "Sort by", sort_text(now_.sort), true);
    add(What::Here, "On this PSP", filter.here == Here::Any ? any : filter.here == Here::Yes ? "Yes" : "No");
    add(What::Fits, "Fits in the free space", filter.fits ? "Yes" : any);
    add(What::Favourites, "Favourites", filter.favourites ? "Yes" : any);
    add_values(What::Genre, "Genre", filter.server.genre, values_.genres);
    add_values(What::Players, "Players", filter.server.players, values_.players);
    add_values(What::Region, "Region", filter.server.region, values_.regions);
    add(What::OnServer, "Favourites in RomM", filter.server.favourites ? "On" : "Off");
    add(What::Clear, "Clear filters", "");
    size_t cursor = 0;
    if (page_.cursor < what_.size()) {
        const auto same = std::ranges::find(what, what_[page_.cursor]);
        if (same != what.end()) cursor = static_cast<size_t>(same - what.begin());
    }
    set_rows(page_, std::move(rows));
    page_.cursor = cursor;
    what_ = std::move(what);
    scroll(page_);
}

FilterPage::Values FilterPage::values(Pick pick) const {
    if (pick == Pick::Sort) {
        Values result{pick, "Sort by", {}, 0};
        for (const Sort sort : allSorts) {
            if (sort == now_.sort) result.chosen = result.names.size();
            result.names.push_back(sort_text(sort));
        }
        return result;
    }
    const RomFilter& server = now_.filter.server;
    const std::string& value = pick == Pick::Genre ? server.genre : pick == Pick::Players ? server.players : server.region;
    Values result{pick, pick == Pick::Genre ? "Genre" : pick == Pick::Players ? "Players" : "Region", {any}, 0};
    const auto& all = pick == Pick::Genre ? values_.genres : pick == Pick::Players ? values_.players : values_.regions;
    result.names.insert(result.names.end(), all.begin(), all.end());
    if (value.empty()) return result;
    // One that the server doesn't have any more can still be on.
    const auto found = std::find(result.names.begin() + 1, result.names.end(), value);
    result.chosen = static_cast<size_t>(found - result.names.begin());
    if (found == result.names.end()) result.names.push_back(value);
    return result;
}

void FilterPage::picked(const Values& all, size_t place) {
    if (place >= all.names.size()) return;
    RomFilter& server = now_.filter.server;
    if (all.what == Pick::Sort) now_.sort = allSorts[place];
    else (all.what == Pick::Genre ? server.genre : all.what == Pick::Players ? server.players : server.region) = place == 0 ? "" : all.names[place];
    list();
}

OwnPage::Keys FilterPage::keys() const {
    Keys keys;
    const Row* const chosen = row();
    if (chosen && chosen->detail != loading) keys.emplace_back(Key::Ok, chosen->opens ? "Choose" : what_[page_.cursor] == What::Clear ? "Clear" : "Change");
    keys.emplace_back(Key::Back, now_ == before_ ? "Back" : "Show the games");
    return keys;
}

OwnPage::Action FilterPage::press(Key key) {
    const Row* const chosen = row();
    if (key != Key::Ok || !chosen || chosen->detail == loading) return {};
    const auto pick = [&](Pick what) { return [open = open_, all = values(what)] { open(all); }; };
    GameFilter& filter = now_.filter;
    switch (what_[page_.cursor]) {
        case What::Sort: return pick(Pick::Sort);
        case What::Genre: return pick(Pick::Genre);
        case What::Players: return pick(Pick::Players);
        case What::Region: return pick(Pick::Region);
        case What::Here: filter.here = filter.here == Here::Any ? Here::Yes : filter.here == Here::Yes ? Here::No : Here::Any; break;
        case What::Fits: filter.fits = !filter.fits; break;
        case What::Favourites: filter.favourites = !filter.favourites; break;
        case What::OnServer: filter.server.favourites = !filter.server.favourites; break;
        case What::Clear: filter = {}; break;
    }
    list();
    return {};
}

OwnPage::Action FilterPage::leave() {
    if (now_ == before_) return {};
    return [use = use_, now = now_] { use(now); };
}

PickPage::PickPage(std::string title, const std::vector<std::string>& names, size_t chosen, std::function<void(size_t)> pick) : pick_(std::move(pick)) {
    page_.title = std::move(title);
    std::vector<Row> rows;
    for (size_t i = 0; i < names.size(); ++i) rows.push_back({.text = names[i], .tick = i == chosen ? Tick::On : Tick::Off});
    page_.cursor = chosen;
    set_rows(page_, std::move(rows));
}

OwnPage::Keys PickPage::keys() const {
    Keys keys = {{Key::Ok, "Choose"}};
    if (page_.rows.size() > page_.shown) keys.emplace_back(Key::Next, "Page");
    return keys;
}

OwnPage::Action PickPage::press(Key key) {
    if (key != Key::Ok || page_.rows.empty()) return {};
    return [pick = pick_, place = page_.cursor] { pick(place); };
}

}  // namespace rb
#endif
