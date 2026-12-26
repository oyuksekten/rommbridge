#include "consoles_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "rb/console.hpp"

#include <algorithm>

namespace rb {
namespace {

uint64_t bytes_of(const std::optional<Missing>& one) { return one ? one->count * one->each : 0; }

}  // namespace

ConsolesPage::ConsolesPage(Of of, std::vector<ConsoleChoice> consoles, std::string_view drive, uint64_t eachList, std::function<void()> go)
    : of_(of), drive_(drive), eachList_(eachList), go_(std::move(go)) {
    for (ConsoleChoice& console : consoles) consoles_.push_back({.console = std::move(console)});
    page_.title = of == Of::Both ? "Lists and covers: which consoles?" : of == Of::Lists ? "Game lists: which consoles?" : "Covers: which consoles?";
    list();
}

bool ConsolesPage::known(const One& one) const { return (!about(true) || one.lists) && (!about(false) || one.covers); }

std::optional<ConsolesPage::Count> ConsolesPage::to_count() const {
    if (failed_) return {};
    for (const bool ticked : {true, false})
        for (const One& one : consoles_) {
            if (one.console.ticked != ticked || known(one)) continue;
            return Count{one.console.platform, about(true) && !one.lists};
        }
    return {};
}

void ConsolesPage::counted(const Count& count, size_t saved, size_t without) {
    const auto one = std::ranges::find(consoles_, count.platform, [](const One& each) { return each.console.platform; });
    if (one == consoles_.end() || !about(count.lists)) return;
    const size_t missing = one->console.games - std::min(one->console.games, saved);
    if (count.lists) {
        one->lists = missing;
    } else {
        one->without = std::min(without, missing);
        one->covers = missing - one->without;
    }
    list();
}

void ConsolesPage::count_failed() {
    failed_ = true;
    request_ = Request::None;
    tell(about_drive("The memory stick can't be read now. Try again.", drive_));
}

void ConsolesPage::measured(uint64_t free, uint64_t eachCover) {
    free_ = free;
    eachCover_ = eachCover;
    list();
}

bool ConsolesPage::take_ready() {
    if (request_ != Request::Counting || !all_counted()) return false;
    request_ = Request::Counted;
    return true;
}
bool ConsolesPage::take_request() {
    if (request_ != Request::Counted) return false;
    const bool ready = all_counted();
    request_ = ready ? Request::None : Request::Counting;
    list();
    return ready;
}

std::vector<int> ConsolesPage::ticked() const {
    std::vector<int> all;
    for (const One& one : consoles_)
        if (one.console.ticked) all.push_back(one.console.platform);
    return all;
}
bool ConsolesPage::all_ticked() const {
    return std::ranges::all_of(consoles_, [](const One& one) { return one.console.ticked; });
}
bool ConsolesPage::all_counted() const {
    return std::ranges::all_of(consoles_, [this](const One& one) { return !one.console.ticked || known(one); });
}

std::optional<Missing> ConsolesPage::sum(bool lists, bool all) const {
    if (!about(lists)) return {};
    Missing missing{.each = lists ? eachList_ : eachCover_};
    for (const One& one : consoles_) {
        if (!one.console.ticked && !all) continue;
        missing.count += (lists ? one.lists : one.covers).value_or(0);
        if (!lists) missing.without += one.without;
    }
    return missing;
}
uint64_t ConsolesPage::bytes(bool all) const { return bytes_of(sum(true, all)) + bytes_of(sum(false, all)); }
bool ConsolesPage::fits() const { return free_ == 0 || bytes(false) <= room_of(free_); }

void ConsolesPage::tell(std::string message) {
    told_ = std::move(message);
    list();
}

void ConsolesPage::list() {
    std::vector<Row> rows;
    const auto size = [](uint64_t bytes) { return bytes == 0 ? "Saved" : size_text(bytes); };
    size_t games = 0, ticked = 0;
    for (const One& one : consoles_) {
        games += one.console.games;
        ticked += one.console.ticked;
    }
    const bool counted = std::ranges::all_of(consoles_, [this](const One& one) { return known(one); });
    rows.push_back({.text = "All consoles",
                    .detail = counted ? size(bytes(true)) : "...",
                    .before = games_text(games),
                    .tick = all_ticked() ? Tick::On : Tick::Off});
    for (const One& one : consoles_)
        rows.push_back({.text = one.console.name,
                        .detail = !known(one) ? "..." : size(one.lists.value_or(0) * eachList_ + one.covers.value_or(0) * eachCover_),
                        .before = games_text(one.console.games),
                        .tick = one.console.ticked ? Tick::On : Tick::Off});
    std::string text = !told_.empty() ? told_ : request_ != Request::None ? "Counting what is saved already..." : "";
    if (text.empty() && !fits()) text = about_drive(std::to_string(spareBytes >> 20) + " MB on the memory stick always stay free.", drive_);
    page_.detail = ticked == consoles_.size() ? "all " + consoles_text(ticked) : std::to_string(ticked) + " of " + consoles_text(consoles_.size());
    page_.shown = text.empty() ? 6 : 5;
    set_rows(page_, std::move(rows));
    page_.message = std::move(text);
}

std::string ConsolesPage::bar() const {
    if (!all_counted()) return "Counting";
    if (ticked().empty()) return "None chosen";
    if (bytes(false) == 0) return "All are saved";
    std::string text = "About " + size_text(bytes(false));
    if (free_ > 0) text += ", " + size_text(free_) + " free: " + (fits() ? "fits" : "too much");
    return text;
}

OwnPage::Keys ConsolesPage::keys() const {
    Keys keys = {{Key::Downloads, "Continue"}, {Key::Ok, "Choose"}};
    if (page_.rows.size() > page_.shown) keys.emplace_back(Key::Next, "Page");
    return keys;
}

void ConsolesPage::move(int by) {
    request_ = Request::None;
    list();
    OwnPage::move(by);
}

OwnPage::Action ConsolesPage::press(Key key) {
    request_ = Request::None;
    if (key != Key::Ok && key != Key::Downloads) {
        list();
        return {};
    }
    failed_ = false;
    told_.clear();
    if (key == Key::Ok) {
        const bool all = !all_ticked();
        if (page_.cursor == 0)
            for (One& one : consoles_) one.console.ticked = all;
        else if (page_.cursor <= consoles_.size()) consoles_[page_.cursor - 1].console.ticked = !consoles_[page_.cursor - 1].console.ticked;
        list();
        return {};
    }
    if (ticked().empty()) {
        tell("Choose at least one console.");
        return {};
    }
    request_ = all_counted() ? Request::Counted : Request::Counting;
    list();
    return request_ == Request::Counted ? go_ : Action();
}

}  // namespace rb
#endif
