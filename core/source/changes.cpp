#include "changes.hpp"

#include <algorithm>
#include <charconv>
#include <ranges>
#include <utility>

namespace rb {
namespace {

constexpr char between = '|';

// Which of two times of one server is the later one. "05" is before "05.25", whatever zone is behind them.
std::pair<std::string, std::string> parts_of(std::string_view time) {
    constexpr size_t seconds = 19;
    std::pair<std::string, std::string> parts(time.substr(0, seconds), "");
    if (parts.first.size() > 10) parts.first[10] = 'T';
    time.remove_prefix(std::min(seconds, time.size()));
    if (time.starts_with('.')) parts.second = time.substr(1, time.find_first_not_of("0123456789", 1) - 1);
    parts.second.erase(parts.second.find_last_not_of('0') + 1);
    return parts;
}
bool is_later(std::string_view a, std::string_view b) { return parts_of(a) > parts_of(b); }
bool is_behind(const Rom& rom, const std::string& time, int id) {
    return is_later(rom.updatedAt, time) || (rom.id > id && !is_later(time, rom.updatedAt));
}

int whole(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() ? std::max(value, 0) : 0;
}

}  // namespace

Changes::Changes(std::string_view since, bool rested) {
    std::string_view fields[5];  // sure_, newest_
    for (std::string_view& field : fields) {
        const size_t end = since.find(between);
        field = since.substr(0, end);
        since.remove_prefix(end == since.npos ? since.size() : end + 1);
    }
    const auto is_time = [](std::string_view text) { return !Romm::second_before(text).empty(); };
    if (is_time(fields[0])) sure_.from = fields[0];
    if ((is_time(fields[0]) || fields[0].empty()) && is_time(fields[2]) && whole(fields[1]) > 0 && whole(fields[3]) > 0)
        sure_ = {sure_.from, whole(fields[1]), std::string(fields[2]), whole(fields[3])};
    newest_ = is_time(fields[4]) ? fields[4] : sure_.time.empty() ? sure_.from : sure_.time;
    over_ = rested ? newest_ : sure_.time;
    now_ = sure_;
}

std::string Changes::since() const {
    if (newest_.empty()) return {};
    std::string text = sure_.from + between + std::to_string(sure_.at) + between + sure_.time + between + std::to_string(sure_.id);
    if (newest_ != sure_.time) text += between + newest_;
    return text;
}

// The last game isn't in its place. It is in the one that it has in these, or nothing is known but the time to begin with.
void Changes::go_back(const std::vector<int>& ids) {
    const auto found = std::ranges::find(ids, now_.id);
    if (found == ids.end()) return start_over(static_cast<int>(ids.size()));
    const int at = static_cast<int>(found - ids.begin()) + 1;
    if (sure_.from == now_.from && sure_.id == now_.id) sure_.at = at;
    now_.at = at;
    passed_.clear();
    left_ = static_cast<int>(ids.size()) - at;
    wentBack_ = true;
}
Api Changes::go_back(Romm& romm, int platform) {
    std::vector<int> ids;
    const Api api = romm.changed_ids(platform, now_.from, ids);
    if (api == Api::Ok) go_back(ids);
    return api;
}
// All that was changed before that time is in the copy.
void Changes::start_over(int games) {
    std::string from = now_.from;
    if (sure_.from == from) sure_ = {std::move(sure_.from)};
    now_ = {std::move(from)};
    passed_.clear();
    left_ = games;
    wentBack_ = true;
}

// When there is more than a page, so that all but the newest ones needn't be read once more the next time.
Api Changes::look_at_newest(Romm& romm, int platform) {
    std::string newest;
    const Api api = romm.newest_change(platform, newest);
    if (api != Api::Ok && api != Api::BadReply) return api;
    looked_ = true;
    if (newest.empty()) return Api::Ok;
    std::string over = Romm::second_before(newest);
    if (over_.empty() || is_later(over, over_)) {
        Place start = sure_;
        over_ = std::move(over);
        now_ = std::move(start);
        passed_.clear();
    }
    if (newest_.empty() || is_later(newest, newest_)) newest_ = std::move(newest);
    return Api::Ok;
}

Api Changes::next(Romm& romm, int platform, std::vector<Rom>& roms, std::vector<int>& unread) {
    roms.clear();
    unread.clear();
    done_ = wentBack_ = false;
    if (!looked_ && (left_ > 0 || (now_.from.empty() && over_.empty()))) return look_at_newest(romm, platform);
    // The last one once more. Behind one that can't be read the page has to begin with the game that was behind it.
    const int again = now_.at > 0 && passed_.empty() ? 1 : 0;
    const int offset = now_.at + static_cast<int>(passed_.size()) - again;
    RomPage page{};
    const Api api = romm.changed(platform, now_.from, offset, limit_ + again, page);
    if ((api == Api::BadReply || api == Api::NoMemory) && limit_ > 1) {
        limit_ /= 2;
        return Api::Ok;
    }
    if (api == Api::BadReply) return pass_one(romm, platform, roms, unread);
    if (api != Api::Ok) return api;
    std::vector<Rom>& games = page.items;
    if (games.empty() && offset < page.total) return Api::BadReply;
    if (again > 0) {
        if (games.empty() || (games.front().id != now_.id && is_behind(games.front(), now_.time, now_.id))) return go_back(romm, platform);
        if (is_later(games.front().updatedAt, now_.time)) return start_over(page.total), Api::Ok;  // it has changed
    } else if (!passed_.empty()) {
        if ((games.empty() ? 0 : games.front().id) != behind_) return go_back(romm, platform);
        if (games.empty()) return left_ = 0, done_ = true, Api::Ok;
    }

    const int end = offset + static_cast<int>(games.size());
    Place place = now_, sure = sure_;
    std::string newest = newest_;
    place.at = end;
    if (!games.empty()) {
        place.time = games.back().updatedAt;
        place.id = games.back().id;
        // The server is asked with this time from now on, once it is known how many it then has up to here.
        const std::string start = Romm::second_before(place.time);
        const auto first = std::ranges::find_if(games, [&](const Rom& rom) { return is_later(rom.updatedAt, start); });
        if (first != games.begin() || offset == 0) {
            place.from = place.time;
            place.at = static_cast<int>(games.end() - first);
        }
        if (newest.empty() || is_later(place.time, newest)) newest = place.time;
    }
    const auto is_over = [&](const Rom& rom) { return !over_.empty() && !is_later(rom.updatedAt.substr(0, 19), over_); };
    const auto last = std::ranges::find_if(games | std::views::reverse, is_over).base();  // behind that one
    if (last != games.begin() && (sure_.time.empty() || is_behind(*(last - 1), sure_.time, sure_.id))) {
        if (last == games.end()) sure = place;
        else sure = {now_.from, offset + static_cast<int>(last - games.begin()), (last - 1)->updatedAt, (last - 1)->id};
    }
    if (again > 0 && games.front().id == now_.id) games.erase(games.begin());
    roms = std::move(games);
    now_ = std::move(place);
    sure_ = std::move(sure);
    newest_ = std::move(newest);
    passed_.clear();
    left_ = std::max(page.total - end, 0);
    done_ = left_ == 0;
    limit_ = std::min(limit_ * 2, perPage);
    return Api::Ok;
}

// The next one can't be read with the others: which one is it, and can it be read alone?
Api Changes::pass_one(Romm& romm, int platform, std::vector<Rom>& roms, std::vector<int>& unread) {
    std::vector<int> ids;
    if (const Api api = romm.changed_ids(platform, now_.from, ids); api != Api::Ok) return api;
    const auto at = static_cast<size_t>(now_.at);
    const size_t next = at + passed_.size();
    if (ids.size() < next || (at > 0 && ids[at - 1] != now_.id) || !std::equal(passed_.begin(), passed_.end(), ids.begin() + now_.at))
        return go_back(ids), Api::Ok;
    if (at > 0 && passed_.empty()) {  // it is in its place, and with its time?
        RomPage page{};
        const Api api = romm.changed(platform, now_.from, now_.at - 1, 1, page);
        if (api != Api::Ok && api != Api::BadReply) return api;
        if (api == Api::BadReply || page.items.empty() || page.items[0].id != now_.id || is_later(page.items[0].updatedAt, now_.time))
            return start_over(static_cast<int>(ids.size())), Api::Ok;
    }
    if (next < ids.size()) {
        const Api api = romm.games({ids[next]}, roms);
        if (api != Api::Ok && api != Api::BadReply) return api;
        passed_.reserve(passed_.size() + 1);
        if (api == Api::BadReply) unread.push_back(ids[next]);
        passed_.push_back(ids[next]);
    }
    behind_ = next + 1 < ids.size() ? ids[next + 1] : 0;
    left_ = static_cast<int>(ids.size() - std::min(ids.size(), next + 1));
    done_ = left_ == 0;
    return Api::Ok;
}

}  // namespace rb
