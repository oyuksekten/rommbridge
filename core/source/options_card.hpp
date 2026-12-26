// The card over Downloads with what the player can do with one game. A PSP has a page for it instead, see options_page.hpp.
// All of it needs App's lock.
#pragma once
#include "page.hpp"
#include "rb/queue.hpp"

#include <string>
#include <vector>

namespace rb {

enum class CardAction { Pause, GoOn, TryAgain, GamePage, Remove };
struct CardOption {
    CardAction action;
    std::string text, detail = {};
    bool operator==(const CardOption&) const = default;
};

// The first one is what X does in Downloads; a finished game has none for it. allPaused: no game in the queue goes on.
std::vector<CardOption> options_for(const Item&, bool allPaused);

struct OptionsCard {
    std::string id;                        // of the Item. Its place in the list can change
    std::vector<CardAction> actions = {};  // one for each row of the card's Page
};
// Lists what can be done now. The cursor stays on its row; when that is gone it goes to the first one, which deletes nothing.
// When it throws, nothing has changed.
void list_options(OptionsCard&, Page&, const Item&, bool allPaused);
// The same with the newest state of the queue. False when the game is no longer there: then close the card.
bool follow_queue(OptionsCard&, Page&, const std::vector<Item>&, bool allPaused);

}  // namespace rb
