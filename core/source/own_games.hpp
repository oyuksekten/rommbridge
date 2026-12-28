// The games and programs on the memory stick that aren't known to be RomM's: what the player has put there by hand. With MyGames they make
// up "My games". Nothing here ever changes or deletes one of their files.
//
// One file on the stick is one entry, by its path. When a game of the server turns out to be that file, the entry stays but isn't shown any
// more, because MyGames has it: see claim. The entries are kept in a file, so that they are there at once at the next start.
//
// The ids are below 0, for this run of the app only, and no two entries ever have the same one. Without a lock: only the Jobs thread
// changes it, and all but the file's reading and writing needs App's.
#pragma once
#ifdef RB_PSP
#include "library.hpp"
#include "my_games.hpp"
#include "rb/files.hpp"
#include "rb/room.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rb {

inline constexpr char programsText[] = "Programs";

struct OwnGame {
    enum Kind : uint8_t { Disc, Eboot, Rom } kind = Disc;
    std::string path = {};  // of an Eboot: its folder
    uint64_t bytes = 0;
    std::string slug = {};   // of its console, as RomM's
    std::string title = {};
    std::string id = {};     // of the disc, empty without one
    bool program = false;    // homebrew
    bool other = false;      // neither a game nor a program. It is only known so that it needn't be read again
    bool unread = false;     // it couldn't be read, so its name is only that of its file
};
inline bool is_own(const Rom& rom) { return rom.id < 0; }
// What an entry is known by among the played games. Its file is what counts there, see PlayedGames::turns_of_files.
std::string own_key(const std::string& path);
inline bool is_own_key(std::string_view key) { return key.starts_with("own:"); }
inline std::string_view path_of_key(std::string_view key) { return key.substr(4); }
// Its file that is started.
std::string file_of(OwnGame::Kind, const std::string& path);

// A name for its picture that no cover of the server has, and the file that it is from.
std::string own_cover(const OwnGame&);
bool is_own_cover(std::string_view cover);
std::string file_of_cover(std::string_view cover);

// A file's name without its ending and what is in brackets behind the game's name: "Kid (USA) [!].sfc" is "Kid".
std::string bare_name(std::string_view stem);

// Which files on the stick are games of the server. The same rules as those by which a look at the stick finds a game there: see Stick::find
// for discs and EBOOTs, and find_game_files for the others.
class RommFiles {
public:
    void add(const Game&, const Folders&);
    // The id of its game, 0 without one.
    int find(const OwnGame&);
    void clear() { places_ = {}; }

private:
    std::vector<std::pair<uint64_t, int>> places_ = {};  // a sum of what a file of the game is known by, and the game
    bool sorted_ = true;
};

class OwnGames final : public MoreGames {
public:
    static constexpr size_t most = 4000, mostBytes = 1 << 20;

    bool known() const { return known_; }  // what the file says
    void begin(std::string server);        // nothing is known; the ids go on
    void take(std::string_view content);
    std::string to_write() const;
    bool changed() const { return changed_; }
    void written(bool well) { changed_ = !well; }

    size_t size() const { return games_.size(); }  // also those that aren't shown
    size_t shown() const { return shown_; }
    std::string file(int id) const;  // that is started, empty without the entry
    std::string key(int id) const;   // see own_key, empty without the entry
    bool is_shown(int id) const;     // as in each_shown
    std::optional<Game> game(int id) const;
    std::optional<OwnGame> entry(size_t place) const;  // by its place, below size()
    // Those that belong to a game of the server.
    void each_of_romm(const std::function<void(std::string_view path, int rom)>&) const;

    // Only for the Jobs thread, with App's lock.
    bool has_room_for(const OwnGame&) const;
    // One whose path isn't here yet. rom: the game of the server that it is. Without room nothing happens.
    void put(const OwnGame&, int rom);
    // Those with these paths, as name_key gives them.
    void drop(const std::vector<std::string>& sortedPaths);
    // Those that are files of these games of the server, by their ids: the slow part, which needs no lock. Then they are that game's.
    std::vector<std::pair<int, int>> files_of(RommFiles&) const;
    void claim(const std::vector<std::pair<int, int>>& ownAndRom);
    int rom_of(int id) const;  // the game of the server that this entry is; 0 without one, or without the entry
    bool drop_rom(int rom);  // the game of the server isn't here any more, so its file isn't either
    // Consoles: how the games of a console are named, and where its files are.
    struct Console {
        std::string slug, name, folder;
        bool operator==(const Console&) const = default;
    };
    void set_console(const Console&);
    const std::vector<Console>& consoles() const { return consoles_; }
    // Whether all games of the server for this console are known and were looked for. Only then "Not in RomM" is said.
    void set_listed(const std::string& slug, bool);
    std::optional<bool> listed(std::string_view slug) const;
    // After anything has changed, here or there: which ones are shown.
    void settle(const MyGames&);

    // For MyGames::order and its consoles.
    void each_shown(const std::function<void(const More&)>&) const override;

    size_t bytes() const;  // in memory

private:
    struct One {
        int id;
        int rom = 0;     // the game of the server that this is, 0: none is known
        uint64_t bytes;
        uint16_t console;
        uint8_t kind, flags;
        bool shown = false;
        std::string data = {};  // path, title and id, with a zero after the first two
        std::string_view part(size_t number) const;
    };
    static constexpr size_t bytesBeside = 24;
    static size_t bytes_in_file(const One& one) { return one.data.size() + bytesBeside; }
    const One* find(int id) const;
    uint16_t console_of(const std::string& slug);

    std::string server_;
    bool known_ = false, changed_ = false;
    int nextId_ = -2;
    size_t shown_ = 0, inFile_ = 0;
    std::vector<Console> consoles_;
    std::map<std::string, bool, std::less<>> listed_;  // by slug
    std::vector<One> games_;  // the newest one last, so their ids go down
};

// For jobs. Nothing when the file can't be read now.
std::optional<std::string> read_own_games(Files&);
bool write_own_games(Files&, std::string content);

}  // namespace rb
#endif
