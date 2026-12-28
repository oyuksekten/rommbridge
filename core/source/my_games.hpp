// "My games": which games of the server are on this PSP, over all consoles, as the looks at the memory stick have found them. It is kept
// in a file, so that the page is there at once at the next start, also without Wi-Fi and before anybody has looked at the stick. The
// looks put it right.
//
// It has all that a game's page, Play and Delete need, but not the hashes: what is downloaded again is asked for again. In memory a game is
// one text, because there can be thousands of them. No server address is in it: each server has its own file, named by a hash.
//
// Without a lock. All but the file's reading and writing needs App's.
#pragma once
#ifdef RB_PSP
#include "library.hpp"
#include "rb/files.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

enum class MySort { Played, Name, Console };
std::string my_sort_text(MySort);  // "Last played"
struct MyFilter {
    std::string console = {};  // its name; empty: all of them
    bool favourites = false;   // MyGames doesn't know them: see `wanted` there
    bool notInRomm = false;    // only those that RomM doesn't have
    bool any() const { return *this != MyFilter(); }
    bool operator==(const MyFilter&) const = default;
};

// What is on, such as "PSP, not in RomM". console: its name as it is shown.
std::string filter_text(const MyFilter&, const std::string& console);

// Others that the same list has, see own_games.hpp.
class MoreGames {
public:
    virtual ~MoreGames() = default;
    struct More {
        int id;
        std::string_view console, name;  // only during the call
        bool last;       // its console comes after all others
        bool notInRomm;  // that is known
    };
    virtual void each_shown(const std::function<void(const More&)>&) const = 0;
};

// The address of a cover as the app's files have it: only its path, and of the query only "ts", which says when the cover was changed. So it
// holds neither the server's address nor a token. Empty for a cover from anywhere else. origin: whose address can go; empty: nobody's.
std::string cover_without_server(const std::string& origin, const std::string& cover);
bool is_kept_cover(std::string_view cover);  // whether it certainly is so already. Quick

class MyGames {
public:
    static constexpr size_t most = 4000;           // games; more of them aren't listed
    static constexpr size_t longest = 32 << 10;    // bytes of one. A game with many hundreds of files isn't listed
    static constexpr size_t mostBytes = 3 << 20;   // of all, so that the file is never too large to be read again

    // Of another server, see server_mark: none of them is known.
    void begin(std::string server);
    const std::string& server() const { return server_; }
    bool known() const { return known_; }  // what the file says
    // Its content. Anything that isn't one counts as none.
    void take(std::string_view content);
    std::string to_write() const;
    bool changed() const { return changed_; }
    void written(bool well) { changed_ = !well; }

    size_t size() const { return games_.size(); }
    bool has(int id) const { return find(id) != nullptr; }
    std::string_view slug_of(int id) const;  // its console's; empty when it isn't here
    std::optional<Game> game(int id) const;  // without what comes from the folders of downloads, see measure
    int id_after(int id) const;  // the next larger one, 0 without one
    // The names of those that have a game, in their order.
    std::vector<std::string> consoles(const MoreGames* more = nullptr, const std::function<bool(int id)>& wanted = {}) const;
    // search: all of its words are in the name. wanted: only those for which it says yes.
    RomOrder order(MySort, const MyFilter&, std::string_view search, const std::function<uint32_t(int id)>& turn_of,
                   const MoreGames* more = nullptr, const std::function<bool(int id)>& wanted = {}) const;

    // What a look has found. False when that was known. What the look didn't know of the game stays.
    bool put(const Game&, const std::string& console);
    bool drop(int id);

    // ---- Which of them were looked at since the start, or since something on the stick changed.
    void look_again();
    std::vector<int> to_look_at(size_t most) const;  // of one console
    void looked_at(const std::vector<int>& ids);

    // ---- Games that nobody has downloaded with this app are found by looking for all games of the saved lists. That takes long, so it is
    // only done when a console's games on the stick or in the list have changed since: then its mark is another one. A mark says that all of
    // them are here, so drop forgets it: the same file can come back, and then the stick looks as it did before.
    uint32_t mark_of(int console) const;
    void set_mark(int console, const std::string& slug, uint32_t mark);
    void forget_marks();
    void forget_mark(const std::string& slug);

    size_t bytes() const;  // in memory

private:
    struct Console {
        std::string name, slug, folder;
        bool operator==(const Console&) const = default;
    };
    struct One {
        int id;
        uint16_t console;  // its place in consoles_
        uint8_t flags;
        bool looked;
        std::string data;  // first its name
    };
    struct Mark {
        std::string slug;
        uint32_t mark;
    };
    static size_t bytes_in_file(size_t data) { return data + 16; }
    const One* find(int id) const;
    std::string pack(const Game&) const;
    std::optional<Game> unpack(const One&) const;

    std::string server_;
    bool known_ = false, changed_ = false;
    std::vector<Console> consoles_;
    std::vector<One> games_;  // by their ids
    size_t inFile_ = 0;       // bytes_in_file of all of them
    std::map<int, Mark> marks_;  // by Platform::id
};

// A game's files without their hashes, for the files that the app keeps. After Rom::fsName: most of them are only that.
class Writer;
class Reader;
void pack_files(Writer&, const Rom&);
void unpack_files(Reader&, Rom&);

// For jobs. Nothing when the file can't be read now.
std::optional<std::string> read_my_games(Files&, const std::string& server);
bool write_my_games(Files&, const std::string& server, std::string content);

}  // namespace rb
#endif
