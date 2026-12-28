#pragma once
#include "rb/batch.hpp"
#include "rb/romm.hpp"
#include "sbui/nav.hpp"

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace rb {

struct Game {
    Rom rom;
    uint64_t bytes = 0;  // of what would be downloaded
    bool downloadable = false;
    bool onThisPs3 = false;
    std::map<int, std::string> licences = {};  // where its licence files belong, by their id in RomM
    std::set<int> licencesHere = {};  // its licence files that are on this PS3, by their id in RomM
    // Of a PSP or PS1 game that is on this PSP, once the memory stick was looked at: its path as Installed has it, and its size there.
    std::string herePath = {};
    uint64_t hereBytes = 0;
    bool hereElsewhere = false;  // not where a download would put it, so that would be a second one
    // onThisPs3 is false, but a zip with its name is where a download would put it, and Play can start that.
    bool hereAsZip = false;
    bool zipDiffers = false;  // that one hasn't the size of RomM's
#ifdef RB_PSP
    // Of a game that isn't RomM's, see own_games.hpp: its file that is started, and whether it is known that RomM doesn't have it.
    std::string ownFile = {};
    bool notInRomm = false;
#endif
    std::optional<OtherName> otherName = {};  // on a PS3, when it was found only by its own id
    // For the player.
    bool is_here() const { return onThisPs3 || hereAsZip; }
};

struct GamePart {
    std::vector<std::optional<Game>> games;  // one for each place; nothing where RomM's answer had no usable game
    int total = 0;
    // No value only when they weren't asked for. When they were and RomM gave none it is an empty vector: otherwise
    // GameList would ask for them again and again.
    std::optional<std::vector<Letter>> letters;
};

// How many games the screen has. A page is all of its full rows.
struct GameShape {
    int columns = 5, shown = 15, fullRows = 2;  // of covers: two full rows and the top of the third
    int page() const { return columns * fullRows; }
};
#ifdef RB_PSP
inline constexpr GameShape coverShape = {1, 7, 7}, listShape = {1, 7, 7};  // the covers are a list here too
#else
inline constexpr GameShape coverShape = {}, listShape = {1, 8, 8};
#endif

// A long list of which only some parts are here. Without lock, network or drive.
class GameList {
public:
    static constexpr int perLoad = 25;
    static constexpr int mostGames = 1000000;  // a larger total counts as this

    explicit GameList(bool withLetters = false);

    int total() const { return total_; }  // -1 until the first part is here
    // Places in the whole list; first is that of the top left game.
    int cursor() const { return cursor_; }
    int first() const { return first_; }
    bool loaded(int place) const;
    const Game* at(int place) const;    // null when it isn't loaded, or can't be shown
    bool is_near(int first) const;      // whether put would take the part that begins there
    std::optional<int> wanted() const;  // the first place of the part to load next
    bool letters_wanted() const { return lettersWanted_; }  // ask for them with the next part
    // The chosen game, what is loaded and the letters stay.
    void shape(GameShape);
    // Ignores a part that is no longer near. Another total means that the library changed: only this part stays.
    // An empty list stays empty: to look again, make a new one.
    void put(int first, GamePart);

    // ---- With the order of the whole list, from a copy of it. Then a part comes from the copy, and what that doesn't have, or has
    // perhaps too old, from the server. Until all of them were asked for, some places of a part can be without a game.
    using Marks = std::bitset<perLoad>;
    struct Wanted {
        int first;
        std::vector<int> ids;  // of all games in the part
    };
    // Another order can come at any time: the cursor stays on its game, and that where it is on the screen. When the game is gone,
    // the cursor stays at its place. Games that are here stay, and `more` are added when they are near, marked as perhaps too old unless
    // they are fresh. When it throws, nothing has changed.
    void order(RomOrder, std::vector<Game> more = {}, bool fresh = false);
    bool ordered() const { return ordered_; }
    const std::vector<int>& ids() const { return ids_; }
    // Those that would be missing around the cursor with this order.
    std::vector<int> missing_with(const RomOrder&) const;
    std::optional<Wanted> wanted_from_copy() const;  // the next part to look for there
    std::optional<Wanted> wanted_from_server() const;  // only those of its places that are marked
    // For Wanted::ids. ask: the server is to be asked for these, whether there is a game or not. Ignored when the order is another one now.
    void put(const Wanted&, std::vector<std::optional<Game>>, Marks ask);
    void forget_marks();  // what is here is as the server has it. A place without a game stays marked
    // Whether a new order has put another game under the cursor, and the player hasn't seen that yet.
    bool cursor_changed() const { return cursorChanged_; }
    void cursor_seen() const { cursorChanged_ = false; }

    bool move(sbui::Move);    // false: Left from the first column or in an empty list, so go to the menu
    void page(bool forward);  // the full rows; the cursor keeps its spot on the screen, or goes to the end that is near
    void jump(bool forward);  // to the next or previous letter
    const std::vector<Letter>& letters() const { return letters_; }
    char letter() const;                // the cursor's, 0 without letters
    // Up to 24 places with a game, the most urgent first; some may have no cover. As a list these are fewer, and all among
    // those that the covers want, so that changing the shape asks for nothing new.
    std::vector<int> pictures() const;
    // For where one picture is shown at a time: the cursor's place, then so many in the direction of the last move, the nearest
    // first, and then behind it.
    std::vector<int> pictures_around(int ahead, int behind) const;
    void each(const std::function<void(Game&)>&);

private:
    struct Part {
        std::vector<std::optional<Game>> games;
        Marks ask = {};
        bool look = false;  // some may be in the copy
    };
    std::vector<int> part_ids(int first) const;
    GameList with_order(RomOrder) const;
    std::vector<int> near() const;
    std::vector<int> kept(std::optional<int> arriving) const;
    void forget_far_parts();
    int row_of(int place) const { return place - place % shape_.columns; }
    void go_to(int place, bool toTop = false);

    GameShape shape_;
    int total_ = -1, cursor_ = 0, first_ = 0;
    bool forward_ = true;  // the last move that changed the row
    bool withLetters_;
    bool lettersWanted_;
    std::vector<Letter> letters_;
    std::map<int, Part> parts_;  // by their first place
    bool ordered_ = false;
    mutable bool cursorChanged_ = false;
    std::vector<int> ids_;
};

}  // namespace rb
