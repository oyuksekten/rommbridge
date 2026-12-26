#include "room_page.hpp"

#include "app_text.hpp"
#include "making_room.hpp"
#include "place_names.hpp"
#include "rb/batch.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t hour = 60 * 60;
constexpr int mostSkipped = 10;  // games in a row that can't be read, before the server gets a pause

constexpr uint64_t most = std::numeric_limits<uint64_t>::max();
uint64_t sum(uint64_t a, uint64_t b) { return a > most - b ? most : a + b; }

bool on_drive(const Item& item, std::string_view drive) {
    return std::ranges::any_of(item.place.files, [&](const auto& file) { return same_name(drive_of(file.second.folder), drive); });
}

#ifdef RB_PSP
std::string name_of(const Installed& game) {
    return !game.title.empty() ? game.title : game.path.substr(game.path.rfind('/') + 1);
}

// One for each row. Discs of a game can have the same title: then it has the disc's id too.
std::vector<std::string> names_of(const std::vector<RoomRow>& rows) {
    std::map<std::string, int> count;
    for (const RoomRow& row : rows) ++count[name_of(row.game)];
    std::vector<std::string> names;
    for (const RoomRow& row : rows) {
        names.push_back(name_of(row.game));
        if (count[names.back()] > 1 && !row.game.key.id.empty()) names.back() += " (" + row.game.key.id + ")";
    }
    return names;
}

const char* server_text(OnServer server) {
    switch (server) {
        case OnServer::Yes: return "Also on RomM";
        case OnServer::OtherFormat: return "Can't be downloaded again yet";
        case OnServer::No: return "Not on RomM";
        case OnServer::Unknown: break;
    }
    return "Checking RomM";
}

// As many of the names as fit the space, and how many there are besides.
std::string names_text(const std::vector<std::string>& names, size_t longest) {
    std::string text;
    size_t shown = 0;
    for (const std::string& name : names) {
        if (shown > 0 && text.size() + 2 + name.size() > longest) break;
        text += (shown > 0 ? ", " : "") + name;
        ++shown;
    }
    return shown < names.size() ? text + " and " + std::to_string(names.size() - shown) + " more" : text;
}
#endif

}  // namespace

std::vector<Item> in_queue_order(std::vector<Item> items) {
    std::ranges::stable_partition(items, [](const Item& item) { return item.total < smallBytes; });
    return items;
}

std::vector<Item> that_fit(const std::vector<Item>& items, uint64_t taken, uint64_t free) {
    std::vector<Item> result;
    for (const Item& item : items) {
        const uint64_t bytes = bytes_needed(item);
        if (sum(taken, bytes) > free) continue;
        taken += bytes;
        result.push_back(item);
    }
    return result;
}

uint64_t taken_by(const std::vector<Item>& queued, const std::string& goesOn, std::string_view drive) {
    uint64_t bytes = spareBytes;
    for (const Item& item : queued)
        if (unfinished(item) && item.id != goesOn && on_drive(item, drive)) bytes = sum(bytes, bytes_needed(item));
    return bytes;
}

uint64_t freed_by(const RoomWish& wish, const std::vector<Item>& queued) {
    uint64_t bytes = 0;
    for (const Item& item : queued)
        if (item.state == State::NeedsAttention && item.id != wish.goesOn && std::ranges::contains(wish.items, item.id, &Item::id))
            bytes = sum(bytes, sum(item.done, item.oldBytes));
    return bytes;
}

RoomNow plan_for(const RoomWish& wish, const std::vector<Installed>& games, const ServerGames& server,
                 const std::vector<Item>& queued, const std::vector<Deletion>& ticked, uint64_t free, std::string_view drive) {
    std::vector<Item> all;
    for (const Item& item : queued)
        if (on_drive(item, drive) && !std::ranges::contains(wish.items, item.id, &Item::id)) all.push_back(item);
    for (const Item& item : wish.items) {
        all.push_back(item);
        all.back().state = State::Waiting;  // one that needs attention for the space would not count
    }
    return {plan_room(games, server, all, ticked, sum(free, freed_by(wish, queued))), taken_by(queued, wish.goesOn, drive)};
}

bool fits_with_confirmed(const RoomNow& now, uint64_t free) {
    uint64_t bytes = 0;
    const bool unfinished = now.taken > spareBytes;  // without one nothing is deleted, also when less than that is free
    for (const size_t at : now.plan.order) {
        if (!unfinished || sum(free, bytes) >= now.taken) break;
        bytes = sum(bytes, now.plan.rows[at].game.bytes);
    }
    return sum(now.plan.free, bytes) >= now.plan.needed;
}

void RoomPage::plan_again() {
    page_.message = about_drive("Looking at the " RB_STORAGE, wish_.drive);
    outdated_ = waiting_ = true;
#ifdef RB_PSP
    list();
#endif
}
void RoomPage::fail(std::string message) {
    if (!outdated_) return OwnPage::fail(std::move(message));
    waiting_ = false;
    page_.message = std::move(message);
}

#ifdef RB_PSP
DeleteQuestion question_about(const RoomPlan& plan) {
    std::vector<std::string> names[4];  // by OnServer
    const std::vector<std::string> all = names_of(plan.rows);
    for (const size_t at : plan.order) names[static_cast<size_t>(plan.rows[at].server)].push_back(all[at]);
    const size_t count = plan.order.size();
    DeleteQuestion question;
    question.title = "Delete " + games_text(count) + "?";
    question.detail = "frees " + size_text(plan.chosen());
    question.message = std::string(count == 1 ? "It is deleted" : "They are deleted one by one,") +
                       " only when the next download needs the space. This can't be undone. Your saves are kept.";
    // The space is for about seven lines. Only of the games that RomM has may some stay without a name.
    const auto& onServer = names[static_cast<size_t>(OnServer::Yes)];
    if (!onServer.empty()) question.rows.push_back({.text = "Also on RomM: " + names_text(onServer, 100), .kind = RowKind::Fact});
    const struct {
        OnServer server;
        const char* text;
        size_t longest;
    } gone[] = {{OnServer::No, "Not on RomM, so gone for good:", 180},
                {OnServer::OtherFormat, "Can't be downloaded again yet:", 100},
                {OnServer::Unknown, "RomM isn't checked yet, so maybe gone for good:", 100}};
    const auto text_of = [&](OnServer server) { return names_text(names[static_cast<size_t>(server)], std::string::npos); };
    const bool fits = std::ranges::all_of(gone, [&](const auto& one) { return text_of(one.server).size() <= one.longest; });
    for (const auto& [server, text, longest] : gone) {
        const auto& found = names[static_cast<size_t>(server)];
        if (found.empty()) continue;
        question.rows.push_back({.text = fits ? text + (" " + text_of(server)) : text, .kind = RowKind::Fact, .tone = Tone::Warning});
        if (fits) continue;
        for (const std::string& name : found) question.rows.push_back({.text = name});
    }
    return question;
}

RoomPage::RoomPage(RoomWish wish, RoomNow now, Ask ask, Go go)
    : wish_(std::move(wish)), plan_(std::move(now.plan)), taken_(now.taken), ask_(std::move(ask)), go_(std::move(go)) {
    page_.title = "Make room";
    uint64_t bytes = 0, unpacked = 0;
    for (const Item& item : wish_.items) {
        bytes = sum(bytes, bytes_needed(item));
        unpacked = sum(unpacked, unpacked_bytes(item));
    }
    // More than the sizes that the player saw.
    if (unpacked > 0)
        note_ = wish_.items.size() == 1 ? item_name(wish_.items[0]) + " needs " + size_text(bytes) + ": the zip and the game in it."
                                        : "The games need " + size_text(bytes) + ", with what is in their zips.";
    if (wish_.skipped > 0)
        note_ += (note_.empty() ? "" : " ") + games_text(wish_.skipped) +
                 (wish_.skipped == 1 ? " is left out: it is here or can't be downloaded." : " are left out: they are here or can't be downloaded.");
    // First, because the page has only one line for it.
    if (!wish_.leftOut.empty()) note_ = wish_.leftOut + (note_.empty() ? "" : " ") + note_;
    page_.message = note_;
    list();
}

void RoomPage::update(RoomNow now) {
    const std::string path = page_.cursor < plan_.rows.size() ? plan_.rows[page_.cursor].game.path : "";
    plan_ = std::move(now.plan);
    taken_ = now.taken;
    const auto same = std::ranges::find(plan_.rows, path, [](const RoomRow& row) { return row.game.path; });
    if (same != plan_.rows.end()) page_.cursor = static_cast<size_t>(same - plan_.rows.begin());
    if (std::exchange(outdated_, false)) page_.message = note_;
    waiting_ = false;
    list();
}

void RoomPage::update(const std::vector<std::pair<std::string, OnServer>>& known) {
    auto at = known.begin();  // both are in the order of the games on the stick
    for (RoomRow& row : plan_.rows) {
        const auto found = std::find_if(at, known.end(), [&](const auto& one) { return one.first == row.game.path; });
        if (found == known.end()) continue;
        row.server = found->second;
        at = found;
    }
    list();
}

void RoomPage::list() {
    std::vector<Row> rows;
    std::vector<std::string> names = names_of(plan_.rows);
    for (const RoomRow& row : plan_.rows)
        rows.push_back({.text = std::move(names[rows.size()]),
                        .detail = size_text(row.game.bytes),
                        .before = server_text(row.server),
                        .tick = row.ticked ? Tick::On : Tick::Off,
                        .tone = row.server == OnServer::Yes       ? Tone::Good
                                : row.server == OnServer::Unknown ? Tone::Plain
                                                                  : Tone::Warning});
    page_.detail = "needed " + size_text(plan_.needed - std::min(plan_.free, plan_.needed)) + ", chosen " + size_text(plan_.chosen());
    page_.shown = page_.message.empty() ? 6 : 5;
    set_rows(page_, std::move(rows));
}

OwnPage::Keys RoomPage::keys() const {
    Keys keys;
    if (outdated_) return keys;
    if (!plan_.rows.empty()) keys.emplace_back(Key::Ok, "Choose");
    keys.emplace_back(Key::Downloads, plan_.enough() ? "Continue" : "Download only what fits");
    if (plan_.rows.size() > page_.shown) keys.emplace_back(Key::Next, "Page");
    return keys;
}

OwnPage::Action RoomPage::press(Key key) {
    if (outdated_) return {};
    if (key == Key::Ok && page_.cursor < plan_.rows.size()) {
        plan_.tick(page_.cursor, !plan_.rows[page_.cursor].ticked);
        page_.message = note_;
        list();
    }
    if (key != Key::Downloads) return {};
    std::vector<Item> items = plan_.enough() ? wish_.items : that_fit(wish_.items, taken_, sum(plan_.free, plan_.chosen()));
    if (items.empty()) {
        page_.message = "None of them fits yet. Choose more games.";
        list();
        return {};
    }
    std::vector<Deletion> ticked = plan_.deletions();
    const bool deletes = !ticked.empty();
    std::function<void()> start = [go = go_, items = std::move(items), ticked = std::move(ticked)] { go(items, ticked); };
    if (!deletes) return start;
    return [ask = ask_, question = question_about(plan_), start = std::move(start)] { ask(question, start); };
}
#endif

void ServerCheck::forget_old(const std::string& origin, uint64_t now) {
    const bool old = complete_ && (now < completed_ || now - completed_ > hour);
    if (origin != origin_ || old) *this = ServerCheck();
}

void ServerCheck::begin(const std::string& origin, std::vector<int> platforms, uint64_t now) {
    forget_old(origin, now);
    now_ = now;
    if (origin == origin_ && platforms == platforms_) return;
    *this = ServerCheck();
    now_ = completed_ = now;
    origin_ = origin;
    platforms_ = std::move(platforms);
    if (!platforms_.empty()) return;
    games_.complete();
    complete_ = true;
}

bool ServerCheck::load(Romm& romm) {
    if (complete_) return true;
    RomPage page;
    const Api api = romm.roms({.platformIds = platforms_}, at_, limit_, page);
    if (api == Api::Ok) {
        games_.add(page.items);
        at_ += static_cast<int>(page.items.size());
        skipped_ = 0;
        limit_ = std::min(limit_ * 2, most);
        if (!page.items.empty() && at_ < page.total) return true;
        games_.complete();
        complete_ = true;
        completed_ = now_;
        return true;
    }
    if (api != Api::BadReply && api != Api::NoMemory) return false;
    // Too large for one reply.
    if (limit_ > 1) {
        limit_ /= 2;
        return true;
    }
    // One game. It is left out, but not when only the memory may have been short, and not too many at once: then the server can
    // have another problem.
    if (api == Api::NoMemory && std::exchange(memoryShortAt_, at_) != at_) return false;
    if (skipped_ == mostSkipped) {
        skipped_ = 0;
        return false;
    }
    ++at_;
    ++skipped_;
    games_.unreadable();
    return true;
}

}  // namespace rb
