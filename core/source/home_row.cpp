#include "home_row.hpp"

#ifdef RB_PSP
#include "rb/console.hpp"

#include <algorithm>
#include <utility>

namespace rb {

HomeCursor move_with_tile(HomeCursor now, int place, int count) {
    const int above = now.place / tileColumns - now.first / tileColumns;
    const int row = place / tileColumns, last = std::max(count - 1, 0) / tileColumns, rows = tilesShown / tileColumns;
    return {place, std::clamp(row - above, 0, std::max(last - rows + 1, 0)) * tileColumns};
}

int HomeRow::place_of(HomeTile tile) const {
    const auto found = std::ranges::find(tiles_, tile);
    return found == tiles_.end() ? -1 : static_cast<int>(found - tiles_.begin());
}

HomeCursor HomeRow::show(std::vector<HomeTile> tiles, HomeCursor now, int consoles, bool touched) {
    if (tiles == tiles_) return now;
    const int before = size();
    const std::vector<HomeTile> old = std::exchange(tiles_, std::move(tiles));
    int place = now.place - before + size();  // of a console
    if (now.place < before) {
        // When it is gone, the one that takes its place.
        place = place_of(old[static_cast<size_t>(now.place)]);
        if (place < 0) place = std::min(now.place, size() - 1);
        if (!touched) place = 0;
    }
    return move_with_tile(now, place, size() + consoles);
}

}  // namespace rb
#endif
