#include "options_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"

#include <algorithm>

namespace rb {

bool can_go_to_top(const Item& item) {
    return item.done == 0 && (item.state == State::Waiting || item.state == State::Paused || item.state == State::NeedsAttention);
}

OptionsPage::OptionsPage(const Item& item, bool allPaused, const Progress& progress, std::function<void(Option, const Item&)> choose)
    : item_(item), choose_(std::move(choose)) {
    page_.title = name_with_console(item);
    page_.detail = "Downloads";
    page_.shown = 6;  // below the message
    list(allPaused, progress);
}

bool OptionsPage::update(const std::vector<Item>& items, bool allPaused, const Progress& progress) {
    const auto now = std::ranges::find(items, item_.id, &Item::id);
    if (now == items.end()) return false;
    item_ = *now;
    list(allPaused, progress);
    return true;
}

void OptionsPage::list(bool allPaused, const Progress& progress) {
    std::vector<Row> rows;
    std::vector<Option> options;
    const auto add = [&](Option option, const char* text, std::string detail = "") {
        rows.push_back({.text = text, .detail = std::move(detail)});
        options.push_back(option);
    };
    const std::string from = std::to_string(percent(item_.done, item_.total)) + "%";
    if (item_.state == State::NeedsAttention) add(Option::TryAgain, "Try again", "starts from " + (item_.done > 0 ? from : "0"));
    if (item_.state == State::Paused) add(Option::Resume, "Resume", item_.done > 0 ? "goes on from " + from : "");
    else if (unfinished(item_)) add(Option::Pause, "Pause");
    if (can_go_to_top(item_)) add(Option::ToTop, "Move to the top");
    if (item_.state != State::Ready) add(Option::GamePage, "Game page");  // for a finished one X opens it
    add(Option::Remove, "Remove from the list",
        item_.state == State::Ready ? "the game stays" : item_.done > 0 ? "deletes what was downloaded of it" : "");
    if (item_.state == State::Ready) add(Option::Delete, "Delete from this " RB_DEVICE, "asks first");
    if (unfinished(item_)) {
        if (allPaused) add(Option::ResumeAll, "Resume all");
        else add(Option::PauseAll, "Pause all");
    }

    std::string message = item_.reason == badCertificate ? certificate_text(item_.origin) : state_text(item_, false, progress);
    if (!message.ends_with('.')) message += ".";
    // The cursor stays on what it was on. When that is gone it goes to the first one, which deletes nothing unfinished.
    size_t cursor = 0;
    if (page_.cursor < options_.size()) {
        const auto same = std::ranges::find(options, options_[page_.cursor]);
        if (same != options.end()) cursor = static_cast<size_t>(same - options.begin());
    }
    set_rows(page_, std::move(rows));
    page_.cursor = cursor;
    page_.message = std::move(message);
    options_ = std::move(options);
    scroll(page_);
}

std::string OptionsPage::bar() const { return size_text(item_.total); }

OwnPage::Action OptionsPage::press(Key key) {
    if (key != Key::Ok || page_.cursor >= options_.size()) return {};
    return [choose = choose_, option = options_[page_.cursor], item = item_] { choose(option, item); };
}

}  // namespace rb
#endif
