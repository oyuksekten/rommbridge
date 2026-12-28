// The tiles of Home that aren't a console's: the app's own ones. They come first, and there can be more or fewer of them at any time, for
// example once it is known what was played last. Then the cursor stays on the tile where the player has it. Without a lock.
#pragma once
#ifdef RB_PSP
#include <cstdint>
#include <vector>

namespace rb {

enum class HomeTile : uint8_t { Continue, MyGames, Favourites };  // in this order

struct HomeCursor {
    int place = 0;  // of the tile, among all of Home
    int first = 0;  // the place of the first one on the screen
    bool operator==(const HomeCursor&) const = default;
};
// The tile under the cursor has another place now, of `count` in all. It stays in the same line of the screen as far as that is possible.
HomeCursor move_with_tile(HomeCursor, int place, int count);

class HomeRow {
public:
    int size() const { return static_cast<int>(tiles_.size()); }
    bool has(int place) const { return place >= 0 && place < size(); }  // or it is a console's
    HomeTile at(int place) const { return tiles_[static_cast<size_t>(place)]; }
    int place_of(HomeTile) const;  // -1 without it

    // Which ones there are now. consoles: how many tiles come after them. touched: the player has used the cursor. Before that it is on the
    // first tile, whichever that is.
    HomeCursor show(std::vector<HomeTile> tiles, HomeCursor, int consoles, bool touched);

private:
    std::vector<HomeTile> tiles_ = {HomeTile::MyGames};
};

}  // namespace rb
#endif
