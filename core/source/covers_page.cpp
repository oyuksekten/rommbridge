#include "covers_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "rb/console.hpp"

#include <algorithm>

namespace rb {

using Stage = AllCovers::Stage;

namespace {

const std::string spareText = std::to_string(spareBytes >> 20) + " MB";

bool going(const SavedNow& one) { return one.all == Stage::Counting || one.all == Stage::Loading; }
bool has_stopped(const SavedNow& one) {
    return one.all == Stage::NoServer || one.all == Stage::NoSaving || one.all == Stage::NoRoom || one.all == Stage::NoOrders;
}
// Why no more of them are saved, or an empty text.
std::string stopped_text(const SavedNow& one, bool lists, std::string_view drive) {
    const std::string all = lists ? "The game lists" : "The covers";
    if (one.all == Stage::NoServer) return all + " stopped because the server doesn't answer.";
    if (one.all == Stage::NoSaving) return about_drive(all + " stopped because nothing can be saved on the memory stick.", drive);
    if (one.all == Stage::NoOrders) return "This RomM can't give whole game lists. A newer version of RomM can.";
    if (one.all == Stage::NoRoom || one.noRoom)
        return about_drive((lists ? "No more game lists are saved: " : "No more covers are saved: ") + spareText + " on the memory stick always stay free.", drive);
    return {};
}
uint64_t room_of(uint64_t free) { return free > spareBytes ? free - spareBytes : 0; }

}  // namespace

std::string covers_text(size_t count) {
    std::string text = games_text(count);  // with its commas
    return text.substr(0, text.find(' ')) + (count == 1 ? " cover" : " covers");
}

std::string lists_left_text(size_t left) { return left == 0 ? "Checking the lists" : "Lists: " + games_text(left) + " left"; }

bool only_lists_fit(const std::optional<Missing>& lists, const std::optional<Missing>& covers, uint64_t free) {
    if (!lists || !covers || lists->count == 0 || free == 0) return false;
    const uint64_t first = lists->count * lists->each;
    return first <= room_of(free) && first + covers->count * covers->each > room_of(free);
}

std::string all_question(const std::optional<Missing>& lists, const std::optional<Missing>& covers, uint64_t free, std::string_view drive) {
    const std::string onStick = about_drive(" on the memory stick.", drive), stayFree = spareText + " always stay free.", last = " Games come first.";
    std::string text;
    if (lists && lists->count == 0) {
        if (!covers) return "All games are in the saved lists. They are compared with the server's once more." + last;
        text = "The saved lists are compared with the server's once more. ";
    }
    if (lists && lists->count > 0 && covers) {
        const uint64_t all = lists->count * lists->each + covers->count * covers->each;
        text = "About " + games_text(lists->count) + (lists->count == 1 ? " isn't" : " aren't") + " in the saved lists, and about " + covers_text(covers->count) +
               (covers->count == 1 ? " is" : " are") + " missing. Together they take " + size_text(all) + onStick;
        if (only_lists_fit(lists, covers, free)) text += " Only the lists fit: " + stayFree;
        else if (free > 0 && all > room_of(free)) text += " There is no room for all of them: " + stayFree;
        return text + " The lists come before the covers, and games before both.";
    }
    const Missing& one = covers ? *covers : *lists;
    const auto counted = [&](size_t count) { return covers ? covers_text(count) : games_text(count); };
    text += "About " + counted(one.count);
    if (covers) text += one.count == 1 ? " is missing. It takes " : " are missing. They take ";
    else text += one.count == 1 ? " isn't in the saved lists. It takes " : " aren't in the saved lists. They take ";
    text += size_text(one.count * one.each) + onStick;
    const uint64_t fit = room_of(free) / one.each;
    if (free > 0 && fit < one.count) text += (fit == 0 ? " There is no room for them now: " : " Only about " + counted(fit) + " fit: ") + stayFree;
    return text + last;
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

std::string CoversPage::state(const SavedNow& one) const {
    const bool lists = &one == &now_.lists;
    const std::string left = (lists ? games_text(one.left) : covers_text(one.left)) + " left";
    switch (one.all) {
        case Stage::Off:
        case Stage::Counted: return "";
        case Stage::Counting: return "Counting";
        case Stage::Loading: return one.after ? "Waits" : lists && one.left == 0 ? "Checking" : left;
        case Stage::Done: return "Done";
        default: return "Stopped, " + left;
    }
}

std::string CoversPage::message() const {
    if (!told_.empty()) return told_;
    for (const SavedNow* one : {&now_.lists, &now_.covers}) {
        if (one->all != Stage::Loading || one->after) continue;
        if (!one->waits.empty()) return one->waits;
        const bool lists = one == &now_.lists, both = (lists ? now_.covers : now_.lists).after;
        return std::string(lists ? "The game lists are coming" : "The covers are coming") + (!both ? "" : lists ? ", and then the covers" : ", and then the game lists") +
               ". You can leave this page.";
    }
    std::string text = stopped_text(now_.lists, true, drive_);
    if (text.empty()) text = stopped_text(now_.covers, false, drive_);
    return text.empty() ? "What is saved shows at once, and the lists also when the server doesn't answer." : text;
}

void CoversPage::list() {
    const auto used = [](const SavedNow& one) { return !one.used ? "" : *one.used == 0 ? "None" : size_text(*one.used); };
    const auto on = [](const SavedNow& one) { return one.save ? "On" : "Off"; };
    std::vector<Row> rows = {{"Download all lists and covers"},
                             {"Save game lists", on(now_.lists)},
                             {"Download all game lists", state(now_.lists)},
                             {"Delete saved game lists", used(now_.lists)},
                             {"Save covers", on(now_.covers)},
                             {"Download all covers", state(now_.covers)},
                             {"Delete saved covers", used(now_.covers)}};
    std::string text = message();
    set_rows(page_, std::move(rows));
    page_.message = std::move(text);
}

bool CoversPage::warns() const {
    if (!told_.empty()) return false;
    for (const SavedNow* one : {&now_.lists, &now_.covers})
        if (one->all == Stage::Loading) return false;  // the message is about that
    return has_stopped(now_.lists) || has_stopped(now_.covers) || now_.lists.noRoom || now_.covers.noRoom;
}

OwnPage::Keys CoversPage::keys() const {
    const auto all = [](bool stops) { return Keys{{Key::Ok, stops ? "Stop" : "Download"}}; };
    const auto remove = [](const SavedNow& one) { return one.used == 0 ? Keys() : Keys{{Key::Ok, "Delete"}}; };
    switch (static_cast<CoversChoice>(page_.cursor)) {
        case CoversChoice::AllOfBoth:
            return all((now_.lists.save || now_.covers.save) && (!now_.lists.save || going(now_.lists)) && (!now_.covers.save || going(now_.covers)));
        case CoversChoice::SaveLists:
        case CoversChoice::SaveCovers: return {{Key::Ok, "Change"}};
        case CoversChoice::AllLists: return all(going(now_.lists));
        case CoversChoice::AllCovers: return all(going(now_.covers));
        case CoversChoice::DeleteLists: return remove(now_.lists);
        case CoversChoice::DeleteCovers: return remove(now_.covers);
    }
    return {};
}

OwnPage::Action CoversPage::press(Key key) {
    if (key != Key::Ok || keys().empty()) return {};
    return [choose = choose_, choice = static_cast<CoversChoice>(page_.cursor)] { choose(choice); };
}

}  // namespace rb
#endif
