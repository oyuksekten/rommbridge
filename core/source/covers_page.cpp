#include "covers_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "rb/console.hpp"

#include <algorithm>

namespace rb {

using Stage = AllCovers::Stage;

namespace {

const std::string spareText = std::to_string(spareBytes >> 20) + " MB";

}  // namespace

std::string stored_text(size_t left) { return games_text(left) + " left"; }

std::string store_question(size_t left, uint64_t each, uint64_t free, std::string_view drive) {
    std::string text = "About " + games_text(left) + (left == 1 ? " isn't stored yet. Its list entry and cover take " : " aren't stored yet. Their lists and covers take ") +
                       size_text(left * each) + about_drive(" on the memory stick.", drive);
    const uint64_t fit = free > spareBytes ? (free - spareBytes) / each : 0;
    if (free > 0 && fit < left)
        text += (fit == 0 ? " There is no room for them now: " : " Only about " + games_text(fit) + " fit: ") + spareText + " always stay free.";
    return text + " Downloads come first.";
}

CoversPage::CoversPage(std::string_view drive, std::function<void(CoversChoice)> choose) : drive_(drive), choose_(std::move(choose)) {
    page_.title = "Lists and covers";
    page_.detail = "Settings";
    list();
}

void CoversPage::update(const CoversNow& now) {
    if (now == now_) return;
    now_ = now;
    list();
}

void CoversPage::tell(std::string message) {
    told_ = std::move(message);
    list();
}

std::string CoversPage::state() const {
    switch (now_.all) {
        case Stage::Off:
        case Stage::Counted: return "";
        case Stage::Counting: return "Counting";
        case Stage::Loading: return stored_text(now_.left);
        case Stage::Done: return "Done";
        default: return "Stopped, " + stored_text(now_.left);
    }
}

std::string CoversPage::message() const {
    if (!told_.empty()) return told_;
    if (now_.all == Stage::Loading) return now_.waits.empty() ? "Your library is being stored. You can leave this page." : now_.waits;
    if (now_.all == Stage::NoServer) return "It stopped because the server doesn't answer. It goes on when Wi-Fi is back or you choose it again.";
    if (now_.all == Stage::NoSaving) return about_drive("It stopped because nothing can be saved on the memory stick.", drive_);
    if (now_.all == Stage::NoRoom || now_.noRoom)
        return about_drive("Nothing more is saved: " + spareText + " on the memory stick always stay free.", drive_);
    return "Saved lists and covers show at once, also when the server doesn't answer.";
}

void CoversPage::list() {
    std::string used = !now_.used ? "" : *now_.used == 0 ? "None" : size_text(*now_.used);
    std::vector<Row> rows = {{"Save lists and covers", now_.save ? "On" : "Off"},
                             {"Store the whole library", state()},
                             {"Delete saved lists and covers", std::move(used)}};
    std::string text = message();
    set_rows(page_, std::move(rows));
    page_.message = std::move(text);
}

bool CoversPage::warns() const {
    return told_.empty() && (now_.all == Stage::NoServer || now_.all == Stage::NoSaving || now_.all == Stage::NoRoom || now_.noRoom);
}

OwnPage::Keys CoversPage::keys() const {
    const bool going = now_.all == Stage::Counting || now_.all == Stage::Loading;
    if (page_.cursor == 0) return {{Key::Ok, "Change"}};
    if (page_.cursor == 1) return {{Key::Ok, going ? "Stop" : "Store"}};
    return now_.used == 0 ? Keys() : Keys{{Key::Ok, "Delete"}};
}

OwnPage::Action CoversPage::press(Key key) {
    if (key != Key::Ok || (page_.cursor == 2 && now_.used == 0)) return {};
    return [choose = choose_, choice = static_cast<CoversChoice>(page_.cursor)] { choose(choice); };
}

}  // namespace rb
#endif
