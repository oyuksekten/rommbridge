#include "played.hpp"

#ifdef RB_PSP
#include "kept_file.hpp"
#include "packing.hpp"
#include "place_names.hpp"
#include "rb/console.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

constexpr std::string_view kind = "RBPL1";
constexpr size_t largest = 256 << 10;
std::string path_of_played() { return data_folder() + "/played.dat"; }

}  // namespace

std::string game_key(const std::string& server, int rom) { return server + ":" + std::to_string(rom); }

void PlayedGames::take(std::string_view content) {
    std::vector<Played> all;
    Reader from(content);
    const uint64_t count = std::min<uint64_t>(from.number(2), most);
    for (uint64_t i = 0; i < count && from.good(); ++i) {
        Played& one = all.emplace_back();
        one.game = from.text();
        one.turn = static_cast<uint32_t>(from.number(4));
        one.times = static_cast<uint32_t>(from.number(4));
        one.when = from.number(8);
        one.file = from.text();
        one.program = from.text();
    }
    if (!from.done() || !std::ranges::is_sorted(all, std::greater(), &Played::turn)) all.clear();
    std::vector<Played> since = std::exchange(games_, std::move(all));
    known_ = true;
    const bool changed = !since.empty();
    // The one that was started first comes first.
    for (auto one = since.rbegin(); one != since.rend(); ++one) {
        const uint32_t times = one->times;
        started(std::move(*one));
        games_.front().times += times - 1;
    }
    changed_ = changed_ || changed;
}

void PlayedGames::started(Played now) {
    const auto old = std::ranges::find(games_, now.game, &Played::game);
    now.times = old == games_.end() ? 1 : old->times + 1;
    now.turn = games_.empty() ? 1 : games_.front().turn + 1;
    std::vector<Played> all;
    all.reserve(games_.size() + 1);
    all.push_back(std::move(now));
    for (Played& one : games_)
        if (one.game != all.front().game && all.size() < most) all.push_back(std::move(one));
    games_ = std::move(all);
    changed_ = true;
}

const Played* PlayedGames::of(std::string_view game) const {
    const auto found = std::ranges::find(games_, game, &Played::game);
    return found == games_.end() ? nullptr : &*found;
}
uint32_t PlayedGames::turn_of(std::string_view game) const {
    const Played* const found = of(game);
    return found ? found->turn : 0;
}

std::map<std::string, uint32_t> PlayedGames::turns_of_files() const {
    std::map<std::string, uint32_t> found;
    for (const Played& one : games_) found.try_emplace(name_key(one.file), one.turn);  // the last start of it comes first
    return found;
}
void PlayedGames::join(std::string_view from, const std::string& to) {
    const auto old = std::ranges::find(games_, from, &Played::game);
    if (old == games_.end() || from == to) return;
    const auto other = std::ranges::find(games_, to, &Played::game);
    if (other != games_.end()) {
        // The one that was started last stays, with its place.
        const auto last = std::min(old, other), first = std::max(old, other);
        last->times += first->times;
        last->game = to;
        games_.erase(first);
    } else {
        old->game = to;
    }
    changed_ = true;
}

std::map<int, uint32_t> PlayedGames::turns(const std::string& server) const {
    std::map<int, uint32_t> found;
    for (const Played& one : games_) {
        const auto [of, rom] = split(one.game, ':');
        if (const auto id = number<int>(rom.value_or("")); id && of == server) found[*id] = one.turn;
    }
    return found;
}

std::optional<std::string> PlayedGames::to_write() {
    if (!known_ || !changed_) return {};
    Writer to;
    to.number(games_.size(), 2);
    for (const Played& one : games_) {
        to.text(one.game);
        to.number(one.turn, 4);
        to.number(one.times, 4);
        to.number(one.when, 8);
        to.text(one.file);
        to.text(one.program);
    }
    changed_ = false;
    return std::move(to.data);
}

std::optional<std::string> read_played(Files& files) {
    KeptFile file = read_kept(files, path_of_played(), kind, largest);
    if (!file.known) return {};
    return std::move(file.content);
}
bool write_played(Files& files, std::string content) { return write_kept(files, path_of_played(), kind, std::move(content)); }

}  // namespace rb
#endif
