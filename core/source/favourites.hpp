// The player's favourites on this PSP, which have nothing to do with those in RomM. They can be games of the server, also when they aren't
// on the memory stick: then all that their page needs is kept here, but no hashes, because a download asks for them again. And they can be
// the player's own files, see own_games.hpp. They are known by the keys of played.hpp, so a game that gets another name stays one.
//
// Without a lock. All but the file's reading and writing needs App's. No server address is in the file.
#pragma once
#ifdef RB_PSP
#include "kept_file.hpp"
#include "my_games.hpp"
#include "rb/files.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

inline constexpr char noRoomForFavourites[] = "There is no room for more favourites. Take one away first.";
inline constexpr char tooLongForFavourites[] = "This game has too many files to be a favourite.";

class Favourites {
public:
    static constexpr size_t most = 500;          // of one server, and the same of the player's own
    static constexpr size_t longest = 16 << 10;  // bytes of one
    static constexpr size_t mostBytes = 512 << 10;  // of all
    // Own ones that turn out to be RomM's aren't refused, so there can be more than that. A file with more than these isn't one.
    static constexpr size_t mostInFile = 2 * most, mostBytesInFile = 1 << 20;

    // What the file says. Before that nothing may be changed here, and nothing is written.
    bool known() const { return known_; }
    // Anything that isn't such a file counts as none.
    void take(std::string_view content);
    // What is to be written when something has changed, and the version that this is. written: that one is in the file now.
    bool changed() const { return unsaved_.any(); }
    std::optional<std::string> to_write() const;
    uint32_t version() const { return unsaved_.now(); }
    void written(uint32_t version) { unsaved_.written(version); }

    bool has(std::string_view key) const { return find(key) != nullptr; }
    // The same, but not when it was a game of another console: the server gave that one's number to this game.
    bool is(std::string_view key, std::string_view slug) const;
    // Why it can't be one, for the player. Empty when it is one now. rom: with the name of its console. Of an own game only the key is kept.
    std::string add(const std::string& key, const Rom& rom);
    void remove(std::string_view key);
    // What is known of it now, such as another name. False when there is nothing new, or it is no favourite. newest: the server has just said so.
    // Then the favourite goes when its number is that of a game of another console.
    bool learn(const std::string& key, const Rom& rom, bool newest = false);
    // The own game `from` turned out to be this one of the server. It stays a favourite, also without room for one more.
    // Nothing changes while that number is marked for a game of another console.
    void join(std::string_view from, const std::string& to, const Rom& rom);

    std::vector<int> ids(const std::string& server) const;  // sorted
    std::vector<std::string> own() const;                   // their keys, sorted
    std::optional<Rom> rom(const std::string& server, int id) const;
    void each(const std::string& server, const std::function<void(int id, std::string_view console, std::string_view name)>&) const;

    size_t bytes() const { return bytes_; }

private:
    struct One {
        std::string key, data;  // data: empty of an own one
    };
    static size_t bytes_of(const One& one) { return one.key.size() + one.data.size() + 4; }
    const One* find(std::string_view key) const;
    std::vector<One>::iterator place_of(std::string_view key);
    void set(One& one, std::string data);

    std::vector<One> games_;  // by their keys
    size_t bytes_ = 0;        // bytes_of all of them
    bool known_ = false;
    Unsaved unsaved_;
};
// The address of a cover without that of its server, which the file never holds. Empty for a cover from anywhere else.
std::string cover_without_server(const std::string& origin, const std::string& cover);
// For jobs. Nothing when the file can't be read now.
std::optional<std::string> read_favourites(Files&);
bool write_favourites(Files&, std::string content);

// What the list of the favourites has besides the games of MyGames: those that aren't on this PSP, and `own`.
class MoreFavourites final : public MoreGames {
public:
    MoreFavourites(const Favourites& all, const MyGames& here, const MoreGames& own) : all_(all), here_(here), own_(own) {}
    void each_shown(const std::function<void(const More&)>&) const override;

private:
    const Favourites& all_;
    const MyGames& here_;
    const MoreGames& own_;
};

}  // namespace rb
#endif
