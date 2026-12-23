#pragma once
#include "rb/romm.hpp"
#include "sbui/nav.hpp"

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
};

struct GamePart {
    std::vector<std::optional<Game>> games;  // one for each place; nothing where RomM's answer had no usable game
    int total = 0;
    // No value only when they weren't asked for. When they were and RomM gave none it is an empty vector: otherwise
    // GameList would ask for them again and again.
    std::optional<std::vector<Letter>> letters;
};

// A long list of which only some parts are here. Without lock, network or drive.
class GameList {
public:
    static constexpr int columns = 5, onePage = 2 * columns, shown = 15, perLoad = 25;  // shown: two full rows and the top of the third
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
    // Ignores a part that is no longer near. Another total means that the library changed: only this part stays.
    // An empty list stays empty: to look again, make a new one.
    void put(int first, GamePart);

    bool move(sbui::Move);    // false: Left from the first column or in an empty list, so go to the menu
    void page(bool forward);  // two full rows; the cursor keeps its spot on the screen, or goes to the end that is near
    void jump(bool forward);  // to the next or previous letter
    const std::vector<Letter>& letters() const { return letters_; }
    char letter() const;                // the cursor's, 0 without letters
    std::vector<int> pictures() const;  // up to 24 places with a game, the most urgent first; some may have no cover
    void each(const std::function<void(Game&)>&);

private:
    std::vector<int> near() const;
    void go_to(int place, bool toTop = false);

    int total_ = -1, cursor_ = 0, first_ = 0;
    bool forward_ = true;  // the last move that changed the row
    bool withLetters_;
    bool lettersWanted_;
    std::vector<Letter> letters_;
    std::map<int, std::vector<std::optional<Game>>> parts_;  // by their first place
};

}  // namespace rb
