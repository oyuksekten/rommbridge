#include "library.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace rb {
namespace {

constexpr size_t mostPictures = 24, mostParts = 4;
constexpr int ahead = 5;  // pictures beyond the screen, as a list

int part_of(int place) { return place - place % GameList::perLoad; }

// The last letter that begins at or before the place.
std::vector<Letter>::const_iterator letter_at(const std::vector<Letter>& letters, int place) {
    const auto next = std::ranges::upper_bound(letters, place, {}, &Letter::first);
    return next == letters.begin() ? letters.end() : next - 1;
}

}  // namespace

GameList::GameList(bool withLetters) : withLetters_(withLetters), lettersWanted_(withLetters) {}

void GameList::shape(GameShape shape) {
    shape_ = shape;
    first_ = row_of(first_);
    go_to(cursor_);
}

bool GameList::loaded(int place) const {
    if (place < 0 || place >= total_) return false;
    const auto part = parts_.find(part_of(place));
    if (part == parts_.end()) return false;
    const auto at = static_cast<size_t>(place % perLoad);
    return part->second.games[at] || (!part->second.ask[at] && !part->second.look);
}

const Game* GameList::at(int place) const {
    if (!loaded(place)) return nullptr;
    const auto& game = parts_.at(part_of(place)).games[static_cast<size_t>(place % perLoad)];
    return game ? &*game : nullptr;
}

// The parts to have here, the most urgent first: at most mostParts.
std::vector<int> GameList::near() const {
    if (total_ < 0) return {0};
    if (total_ == 0) return {};
    std::vector<int> parts = {part_of(cursor_)};
    const int top = part_of(first_), bottom = part_of(std::min(first_ + shape_.shown, total_) - 1);
    for (int part = top; part <= bottom; part += perLoad)
        if (part != parts.front()) parts.push_back(part);
    const int before = top - perLoad, after = bottom + perLoad;
    for (const int part : {forward_ ? after : before, forward_ ? before : after})
        if (part >= 0 && part < total_) parts.push_back(part);
    return parts;
}

// The near parts, and while there is room those next to them that are here or arriving: they are near again when the shape
// changes back.
std::vector<int> GameList::kept(std::optional<int> arriving) const {
    std::vector<int> parts = near(), others;
    const auto add = [&](int part) {
        const auto beside = [&](int other) { return std::abs(other - part) == perLoad; };
        if (!std::ranges::contains(parts, part) && std::ranges::any_of(parts, beside)) others.push_back(part);
    };
    for (const auto& [part, games] : parts_) add(part);
    if (arriving && *arriving < total_ && !parts_.contains(*arriving)) add(*arriving);
    std::ranges::stable_sort(others, {}, [&](int part) { return std::abs(part - part_of(cursor_)); });
    for (const int part : others)
        if (parts.size() < mostParts) parts.push_back(part);
    return parts;
}

bool GameList::is_near(int first) const { return std::ranges::contains(kept(first), first); }

std::optional<int> GameList::wanted() const {
    const std::vector<int> parts = near();
    for (const int part : parts)
        if (!parts_.contains(part)) return part;
    if (lettersWanted_ && !parts.empty()) return parts.front();
    return {};
}

void GameList::put(int first, GamePart part) {
    if (!is_near(first)) return;
    // Always a full part: places that the answer left out can't be shown, and aren't asked for again.
    part.games.resize(perLoad);
    std::map<int, Part> added;  // what needs memory comes first
    added.emplace(first, Part{std::move(part.games)});
    const int total = std::clamp(part.total, 0, mostGames);
    if (total_ >= 0 && total != total_) {
        parts_.clear();
        letters_.clear();
        lettersWanted_ = withLetters_;
    }
    total_ = total;
    if (part.letters) {
        letters_ = std::move(*part.letters);
        lettersWanted_ = false;
    }
    parts_.erase(first);
    parts_.merge(added);
    go_to(std::clamp(cursor_, 0, std::max(total_ - 1, 0)));
}

// ---- With an order

std::vector<int> GameList::part_ids(int first) const {
    const auto from = ids_.begin() + first;
    return {from, from + std::min<std::ptrdiff_t>(perLoad, total_ - first)};
}

// A list without games that has this order, and the cursor where it belongs.
GameList GameList::with_order(RomOrder order) const {
    GameList list;
    list.shape_ = shape_;
    list.forward_ = forward_;
    list.ordered_ = true;
    list.cursorChanged_ = cursorChanged_;
    list.ids_ = std::move(order.ids);
    list.letters_ = std::move(order.letters);
    list.total_ = static_cast<int>(std::min<size_t>(list.ids_.size(), mostGames));
    list.cursor_ = std::clamp(cursor_, 0, std::max(list.total_ - 1, 0));
    list.first_ = std::min(first_, row_of(list.cursor_));
    const Game* const here = at(cursor_);
    const int id = ordered_ && cursor_ < total_ ? ids_[static_cast<size_t>(cursor_)] : here ? here->rom.id : 0;
    if (id != 0) {
        const auto place = std::find(list.ids_.begin(), list.ids_.begin() + list.total_, id) - list.ids_.begin();
        if (place < list.total_) {
            list.cursor_ = static_cast<int>(place);
            list.first_ = std::max(row_of(list.cursor_) - (row_of(cursor_) - first_), 0);
        } else {
            list.cursorChanged_ = true;
        }
    }
    list.go_to(list.cursor_);
    return list;
}

std::vector<int> GameList::missing_with(const RomOrder& order) const {
    const GameList list = with_order(order);
    std::vector<int> missing;
    for (const int first : list.near())
        for (const int id : list.part_ids(first)) {
            const bool here = std::ranges::any_of(parts_, [&](const auto& part) {
                return std::ranges::any_of(part.second.games, [&](const std::optional<Game>& game) { return game && game->rom.id == id; });
            });
            if (!here) missing.push_back(id);
        }
    return missing;
}

void GameList::order(RomOrder order, std::vector<Game> more, bool fresh) {
    GameList list = with_order(std::move(order));
    for (const int first : list.near()) list.parts_[first].games.resize(perLoad);
    // Nothing throws from here.
    for (auto& [first, part] : list.parts_)
        for (int i = 0; i < perLoad && first + i < list.total_; ++i) {
            const int id = list.ids_[static_cast<size_t>(first + i)];
            const auto at = static_cast<size_t>(i);
            for (auto& [start, old] : parts_)
                for (size_t j = 0; j < perLoad; ++j)
                    if (old.games[j] && old.games[j]->rom.id == id) {
                        part.games[at] = std::move(old.games[j]);
                        old.games[j].reset();
                        part.ask[at] = old.ask[j];
                    }
            for (Game& game : more)
                if (!part.games[at] && game.rom.id == id) {
                    part.games[at] = std::move(game);
                    game.rom.id = 0;
                    part.ask.set(at, !fresh);
                }
            part.look = part.look || !part.games[at];
        }
    *this = std::move(list);
}

std::optional<GameList::Wanted> GameList::wanted_from_copy() const {
    if (!ordered_) return {};
    for (const int first : near()) {
        const auto part = parts_.find(first);
        if (part == parts_.end() || part->second.look) return Wanted{first, part_ids(first)};
    }
    return {};
}
std::optional<GameList::Wanted> GameList::wanted_from_server() const {
    if (!ordered_) return {};
    for (const int first : near()) {
        const auto part = parts_.find(first);
        if (part == parts_.end() || part->second.look || part->second.ask.none()) continue;
        Wanted wanted{first, part_ids(first)};
        size_t at = 0;
        std::erase_if(wanted.ids, [&](int) { return !part->second.ask[at++]; });
        return wanted;
    }
    return {};
}

void GameList::put(const Wanted& wanted, std::vector<std::optional<Game>> games, Marks ask) {
    if (!ordered_ || wanted.first >= total_ || !is_near(wanted.first)) return;
    const std::vector<int> ids = part_ids(wanted.first);
    std::map<int, Part> added;  // what needs memory comes first
    Part& part = added[wanted.first];
    part.games.resize(perLoad);
    part.look = true;
    const auto old = parts_.find(wanted.first);
    if (old != parts_.end()) {
        part.ask = old->second.ask;
        part.look = old->second.look;
    }
    size_t used = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto from = static_cast<size_t>(std::ranges::find(wanted.ids, ids[i]) - wanted.ids.begin());
        used += from < wanted.ids.size();
        if (from < wanted.ids.size() && from < games.size() && (games[from] || old == parts_.end() || !old->second.games[i] || !ask[from])) {
            part.games[i] = std::move(games[from]);
            part.ask[i] = ask[from];
        } else if (old != parts_.end()) {
            part.games[i] = std::move(old->second.games[i]);
        }
    }
    if (used == ids.size()) part.look = false;
    parts_.erase(wanted.first);
    parts_.merge(added);
    go_to(cursor_);
}

void GameList::forget_marks() {
    for (auto& [first, part] : parts_)
        for (size_t i = 0; i < perLoad; ++i)
            if (part.games[i]) part.ask.reset(i);
}

void GameList::forget_far_parts() {
    const std::vector<int> parts = kept({});
    std::erase_if(parts_, [&](const auto& part) { return !std::ranges::contains(parts, part.first); });
}

// Scrolls no more than needed, and forgets the parts that are no longer near.
void GameList::go_to(int place, bool toTop) {
    cursor_ = place;
    const int row = row_of(place), above = shape_.page() - shape_.columns;  // above: the full rows before the last one
    first_ = toTop ? row : std::clamp(first_, std::max(row - above, 0), row);
    first_ = std::min(first_, std::max(row_of(std::max(total_ - 1, 0)) - above, 0));
    forget_far_parts();
}

bool GameList::move(sbui::Move move) {
    if (total_ <= 0) return move != sbui::Move::Left;
    const int next = sbui::grid_move(cursor_, total_, shape_.columns, move);
    if (next < 0) return false;
    if (row_of(next) != row_of(cursor_)) forward_ = next > cursor_;
    go_to(next);
    return true;
}

void GameList::page(bool forward) {
    if (total_ <= 0) return;
    const int by = forward ? shape_.page() : -shape_.page(), next = std::clamp(cursor_ + by, 0, total_ - 1);
    if (next == cursor_) return;
    forward_ = forward;
    first_ = std::max(first_ + by, 0);
    go_to(next);
}

void GameList::jump(bool forward) {
    auto to = letters_.cend();
    if (forward) {
        to = std::ranges::upper_bound(letters_, cursor_, {}, &Letter::first);
    } else {
        // From inside a letter to the one before it. Two letters can begin at the same place.
        const auto here = letter_at(letters_, cursor_);
        if (here == letters_.cend()) return;
        to = std::ranges::lower_bound(letters_, here->first, {}, &Letter::first);
        if (to != letters_.cbegin()) --to;
    }
    if (to == letters_.cend() || to->first == cursor_ || to->first >= total_) return;
    forward_ = forward;
    go_to(to->first, true);
}

char GameList::letter() const {
    const auto found = letter_at(letters_, cursor_);
    return found == letters_.end() ? '\0' : found->name;
}

std::vector<int> GameList::pictures() const {
    const int row = row_of(cursor_);
    std::vector<int> rows = {row};
    for (int other = first_; other < first_ + shape_.shown; other += shape_.columns)
        if (other != row) rows.push_back(other);
    const int before = first_ - shape_.columns, after = first_ + shape_.shown;
    if (shape_.columns == 1) {
        for (int i = 0; i < ahead; i++) rows.push_back(forward_ ? after + i : before - i);
    } else {
        rows.push_back(forward_ ? after : before);
        rows.push_back(forward_ ? before : after);
    }

    std::vector<int> places;
    const auto add = [&](int place) {
        if (at(place) && places.size() < mostPictures) places.push_back(place);
    };
    add(cursor_);
    // From left to right wherever the cursor is, so that moving inside a row drops no picture.
    for (const int start : rows)
        for (int place = start; place < start + shape_.columns; place++)
            if (place != cursor_) add(place);
    return places;
}

std::vector<int> GameList::pictures_around(int ahead, int behind) const {
    std::vector<int> places;
    const auto add = [&](int place) {
        if (at(place)) places.push_back(place);
    };
    const int forward = forward_ ? 1 : -1;
    add(cursor_);
    for (int i = 1; i <= ahead; ++i) add(cursor_ + forward * i);
    for (int i = 1; i <= behind; ++i) add(cursor_ - forward * i);
    return places;
}

void GameList::each(const std::function<void(Game&)>& change) {
    for (auto& [first, part] : parts_)
        for (std::optional<Game>& game : part.games)
            if (game) change(*game);
}

}  // namespace rb
