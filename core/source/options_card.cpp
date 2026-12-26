#include "options_card.hpp"

#include "app_text.hpp"

#include <algorithm>

namespace rb {

std::vector<CardOption> options_for(const Item& item, bool allPaused) {
    std::vector<CardOption> options;
    if (item.state == State::NeedsAttention) options.push_back({CardAction::TryAgain, "Try again"});
    else if (item.state == State::Paused || (allPaused && unfinished(item))) options.push_back({CardAction::GoOn, "Go on"});
    else if (unfinished(item)) options.push_back({CardAction::Pause, "Pause"});
    options.push_back({CardAction::GamePage, "Open the game's page"});
    const bool deletes = item.state != State::Ready && item.done > 0;  // a finished game stays
    options.push_back({CardAction::Remove, "Remove from the list", deletes ? "deletes what has arrived" : ""});
    return options;
}

void list_options(OptionsCard& card, Page& page, const Item& item, bool allPaused) {
    std::vector<Row> rows;
    std::vector<CardAction> actions;
    for (CardOption& option : options_for(item, allPaused)) {
        rows.push_back({.text = std::move(option.text), .detail = std::move(option.detail)});
        actions.push_back(option.action);
    }
    size_t cursor = 0;
    if (page.cursor < card.actions.size()) {
        const auto same = std::ranges::find(actions, card.actions[page.cursor]);
        if (same != actions.end()) cursor = static_cast<size_t>(same - actions.begin());
    }
    card.actions = std::move(actions);
    page.cursor = cursor;
    set_rows(page, std::move(rows));
}

bool follow_queue(OptionsCard& card, Page& page, const std::vector<Item>& items, bool allPaused) {
    const auto now = std::ranges::find(items, card.id, &Item::id);
    if (now == items.end()) return false;
    list_options(card, page, *now, allPaused);
    return true;
}

}  // namespace rb
