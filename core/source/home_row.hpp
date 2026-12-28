// The tiles of Home that aren't a console's: the app's own ones. They come first, and there can be more or fewer of them at any time, for
// example once it is known what was played last. Then the cursor stays on the tile where the player has it. Without a lock.
#pragma once
#ifdef RB_PSP
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace rb {

enum class HomeTile : uint8_t { Continue, MyGames, Favourites, Collections };  // in this order

struct HomeCursor {
    int place = 0;  // of the tile, among all of Home
    int first = 0;  // the place of the first one on the screen
    bool operator==(const HomeCursor&) const = default;
};
// The tile under the cursor has another place now, of `count` in all. It stays in the same line of the screen as far as that is possible.
HomeCursor move_with_tile(HomeCursor, int place, int count);

// Needs no memory of its own, so that the row can always change.
class HomeTiles {
public:
    HomeTiles(std::initializer_list<HomeTile> tiles) {
        for (const HomeTile tile : tiles) add(tile);
    }
    void add(HomeTile tile) { tiles_[count_++] = tile; }
    const HomeTile* begin() const { return tiles_.data(); }
    const HomeTile* end() const { return begin() + count_; }
    HomeTile operator[](size_t place) const { return tiles_[place]; }
    bool operator==(const HomeTiles&) const = default;

private:
    std::array<HomeTile, 4> tiles_ = {};  // one of each at most
    size_t count_ = 0;
};

class HomeRow {
public:
    int size() const { return static_cast<int>(tiles_.end() - tiles_.begin()); }
    bool has(int place) const { return place >= 0 && place < size(); }  // or it is a console's
    HomeTile at(int place) const { return tiles_[static_cast<size_t>(place)]; }
    int place_of(HomeTile) const;  // -1 without it

    // Which ones there are now. consoles: how many tiles come after them. touched: the player has used the cursor. Before that it is on the
    // first tile, whichever that is.
    HomeCursor show(const HomeTiles&, HomeCursor, int consoles, bool touched) noexcept;

private:
    HomeTiles tiles_ = {HomeTile::MyGames};
};

}  // namespace rb
#endif
