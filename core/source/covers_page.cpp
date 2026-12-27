#include "covers_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "pace.hpp"
#include "psp_text.hpp"
#include "rb/console.hpp"

#include <algorithm>

namespace rb {

using Stage = AllCovers::Stage;

namespace {

const std::string spareText = std::to_string(spareBytes >> 20) + " MB";

bool going(const SavedNow& one) { return one.all == Stage::Counting || one.all == Stage::Loading; }
bool has_stopped(const SavedNow& one) {
    return one.nowhere || one.all == Stage::NoServer || one.all == Stage::NoSaving || one.all == Stage::NoRoom || one.all == Stage::NoOrders;
}
// Why no more of them are saved, or an empty text.
std::string stopped_text(const SavedNow& one, bool lists, std::string_view drive) {
    const std::string all = lists ? "The game lists" : "The covers";
    if (one.nowhere) return all + " stopped because none of the chosen consoles is on Home now.";
    if (one.all == Stage::NoServer) return all + " stopped because the server doesn't answer.";
    if (one.all == Stage::NoSaving) return about_drive(all + " stopped because nothing can be saved on the memory stick.", drive);
    if (one.all == Stage::NoOrders) return "This RomM can't give whole game lists. A newer version of RomM can.";
    if (one.all == Stage::NoRoom || one.noRoom)
        return about_drive((lists ? "No more game lists are saved: " : "No more covers are saved: ") + spareText + " on the memory stick always stay free.", drive);
    return {};
}

}  // namespace

uint64_t room_of(uint64_t free) { return free > spareBytes ? free - spareBytes : 0; }

std::string covers_text(size_t count) { return number_text(count) + (count == 1 ? " cover" : " covers"); }

std::string left_text(const SavedNow& one, bool lists) {
    if (one.left == 0) return lists ? "Checking the lists" : "Checking the covers";
    return (lists ? "Lists: " + games_text(one.left) : covers_text(one.left)) + " left, " + std::to_string(one.percent) + "%" +
           (one.time && one.waits.empty() ? ", " + about_time(*one.time, 1) : "");
}

bool only_lists_fit(const std::optional<Missing>& lists, const std::optional<Missing>& covers, uint64_t free) {
    if (!lists || !covers || lists->count == 0 || free == 0) return false;
    const uint64_t first = lists->count * lists->each;
    return first <= room_of(free) && first + covers->count * covers->each > room_of(free);
}

std::string all_question(const std::optional<Missing>& lists, const std::optional<Missing>& covers, uint64_t free, std::string_view drive) {
    // Only when it is known for all of them.
    std::optional<uint64_t> time = 0;
    for (const auto* one : {&lists, &covers}) {
        const auto seconds = *one ? seconds_for((*one)->count, (*one)->perHour) : 0;
        time = time && seconds ? std::optional(*time + *seconds) : std::nullopt;
    }
    const std::string onStick = about_drive(" on the memory stick", drive) + (time ? " and " + about_time(*time, 1) : "") + ".";
    const std::string stayFree = spareText + " always stay free.", last = " Games come first.";
    std::string text;
    if (covers && covers->count == 0 && !lists)
        return "All covers are saved, but " + games_text(covers->without) + " had none. The server is asked for " +
               (covers->without == 1 ? "it" : "them") + " once more." + last;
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

CoversPage::CoversPage(Of of, std::string_view drive, std::function<void(CoversChoice)> choose)
    : of_(of), drive_(drive), choose_(std::move(choose)) {
    page_.title = of == Of::Both ? "Lists and covers" : of == Of::Lists ? "Game lists" : "Covers";
    page_.detail = of == Of::Both ? "Settings" : "Lists and covers";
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

CoversChoice CoversPage::choice() const { return static_cast<CoversChoice>(static_cast<size_t>(of_) * 3 + page_.cursor); }

std::vector<const SavedNow*> CoversPage::shown() const {
    if (of_ == Of::Both) return {&now_.lists, &now_.covers};
    return {of_ == Of::Lists ? &now_.lists : &now_.covers};
}

std::string CoversPage::state(const SavedNow& one) const {
    const bool lists = &one == &now_.lists;
    const std::string left = (lists ? games_text(one.left) : covers_text(one.left)) + " left";
    switch (one.all) {
        case Stage::Off: return one.nowhere ? "Stopped" : "";
        case Stage::Counted: return "";
        case Stage::Counting: return "Counting";
        case Stage::Loading:
            if (one.after) return "Comes next";
            if (one.left == 0) return "Checking";
            return number_text(one.total - one.left) + " of " + (lists ? games_text(one.total) : covers_text(one.total)) + ", " +
                   std::to_string(one.percent) + "%";
        case Stage::Done: return "Done";
        default: return "Stopped, " + left;
    }
}

Row CoversPage::row_of(std::string name, const SavedNow& one) const {
    Row row = {.text = std::move(name), .detail = state(one), .opens = of_ == Of::Both};
    if (one.all == Stage::Loading && !one.after && one.left > 0) row.percent = one.percent;
    // On the first page what is saved says more than that all of it came.
    if (of_ == Of::Both && one.used && (row.detail.empty() || one.all == Stage::Done))
        row.detail = (*one.used == 0 ? "None" : size_text(*one.used)) + " saved";
    return row;
}

std::string CoversPage::message() const {
    if (!told_.empty()) return told_;
    for (const SavedNow* one : shown()) {
        const bool lists = one == &now_.lists;
        if (one->all != Stage::Loading) continue;
        if (one->after) {
            if (of_ == Of::Both) continue;  // the other one's
            return std::string(lists ? "The game lists come after the covers." : "The covers come after the game lists.") + " You can leave this page.";
        }
        if (!one->waits.empty()) return one->waits;
        const std::string what = lists ? "the game lists" : "the covers";
        std::string text = one->left == 0 ? "Comparing " + what + " with the server's"
                           : !one->time   ? "Working out the time left"
                                          : about_time(*one->time, 1) + " left for " + what;
        if (text.starts_with("about") || text.starts_with("less")) text[0] = text[0] == 'a' ? 'A' : 'L';
        return text + ". You can leave this page.";
    }
    for (const SavedNow* one : shown())
        if (std::string text = stopped_text(*one, one == &now_.lists, drive_); !text.empty()) return text;
    switch (of_) {
        case Of::Both: return "Saved lists and covers show at once, without a download.";
        case Of::Lists: return "Saved lists show at once, also when the server doesn't answer.";
        case Of::Covers: return "Saved covers show at once and aren't downloaded again.";
    }
    return {};
}

void CoversPage::list() {
    std::vector<Row> rows;
    if (of_ == Of::Both) {
        rows = {row_of("Game lists", now_.lists), row_of("Covers", now_.covers), {"Download both"}};
    } else {
        const SavedNow& one = *shown().front();
        rows = {row_of("Download all", one),
                {"Save while browsing", one.save ? "On" : "Off"},
                {of_ == Of::Lists ? "Delete saved game lists" : "Delete saved covers", !one.used ? "" : *one.used == 0 ? "None" : size_text(*one.used)}};
    }
    std::string text = message();
    set_rows(page_, std::move(rows));
    page_.message = std::move(text);
}

bool CoversPage::warns() const {
    const std::vector<const SavedNow*> all = shown();
    // Then the message is about that.
    if (!told_.empty() || std::ranges::any_of(all, [](const SavedNow* one) { return one->all == Stage::Loading; })) return false;
    return std::ranges::any_of(all, [](const SavedNow* one) { return has_stopped(*one) || one->noRoom; });
}

OwnPage::Keys CoversPage::keys() const {
    const auto all = [](bool stops) { return Keys{{Key::Ok, stops ? "Stop" : "Download"}}; };
    const auto one = [&](const SavedNow& half) { return half.nowhere ? Keys{{Key::Ok, "Cancel"}} : all(going(half)); };
    const auto remove = [](const SavedNow& one) { return one.used == 0 ? Keys() : Keys{{Key::Ok, "Delete"}}; };
    switch (choice()) {
        case CoversChoice::OpenLists:
        case CoversChoice::OpenCovers: return {{Key::Ok, "Open"}};
        case CoversChoice::AllOfBoth: return all(going(now_.lists) && going(now_.covers));
        case CoversChoice::AllLists: return one(now_.lists);
        case CoversChoice::AllCovers: return one(now_.covers);
        case CoversChoice::SaveLists:
        case CoversChoice::SaveCovers: return {{Key::Ok, "Change"}};
        case CoversChoice::DeleteLists: return remove(now_.lists);
        case CoversChoice::DeleteCovers: return remove(now_.covers);
    }
    return {};
}

OwnPage::Action CoversPage::press(Key key) {
    if (key != Key::Ok || keys().empty()) return {};
    return [choose = choose_, choice = choice()] { choose(choice); };
}

}  // namespace rb
#endif
