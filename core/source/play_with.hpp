// Which program starts a retro game: what the player has set for each console and on a PSP for single games, with its file, the page that Play
// asks with, and those in Settings. All but the file's reading and writing needs App's lock.
#pragma once
#include "kept_file.hpp"
#include "own_page.hpp"
#ifdef RB_PSP
#include "play.hpp"
#else
#include "emulators.hpp"
#endif

#include <map>
#include <optional>
#include <string_view>

namespace rb {

inline constexpr char noRoomForChoices[] = "There is no room for more games with their own emulator. Take one back first.";

// The settings, by the console's slug, and by the game's key as in played.hpp: that one comes first. Without any Play asks.
class PlayChoices {
public:
    static constexpr size_t mostGames = 500;
    struct OfGame {
        std::string game, id = {}, name = {};  // name: the program's, for the game's page
        std::string slug = {};                 // the console of the game. Empty in the first version of the file
        bool operator==(const OfGame&) const = default;
    };

    // The id of a program, or an empty text.
    std::string of(const std::string& slug) const;
    void choose(const std::string& slug, std::string id);  // an empty id: ask each time
    std::vector<std::string> consoles() const;             // that have a setting
    // Null without one, or when it was for a game of another console: the server gave that one's number to this game.
    const OfGame* of_game(std::string_view game, std::string_view slug = {}) const;
    // An empty id: as its console says. Why it can't be kept, for the player. Empty when it is.
    std::string choose_for_game(OfGame);
    const std::vector<OfGame>& games() const { return games_; }  // the oldest first
    // The own game `from` turned out to be `to` of the server, on this console. What was chosen for that already stays, and what was chosen for
    // `from` stays there when that was for another console.
    void join(std::string_view from, const std::string& to, const std::string& slug);

    // Whether it is known what the file says. Until then nothing is written, so that nothing in it gets lost.
    bool known() const { return known_; }
    // What the player has chosen since stays. A damaged file counts as none. The first version of it has no sum: there each line that isn't a
    // setting counts as none. False when one that was chosen since has no room besides those in the file: then it isn't kept.
    bool take(std::string_view file);
    // As in PlayedGames.
    bool changed() const { return unsaved_.any(); }
    std::optional<std::string> to_write() const;
    uint32_t version() const { return unsaved_.now(); }
    void written(uint32_t version) { unsaved_.written(version); }

private:
    std::map<std::string, std::string> chosen_;
    std::vector<OfGame> games_;  // before the file is known also with empty ids, for what was taken away
    bool known_ = false;
    Unsaved unsaved_;
};
// For jobs. Nothing when the file can't be read now.
std::optional<std::string> read_play_choices(Files&);
bool write_play_choices(Files&, const std::string&);

// "Play with", before a game starts.
class PlayWithPage final : public OwnPage {
public:
    enum class For { Once, Console, Game };
    // set: the program of the setting, when that can't start the game.
    PlayWithPage(const std::string& game, Programs, const std::string& set, std::function<void(const Program&, For)> use);

    Keys keys() const override {
        return {{Key::Ok, "Play"},
                {Key::Select, "Always use this one"},
#ifdef RB_PSP
                {Key::Search, "Always for this game"},
#endif
        };
    }
    Action press(Key) override;

private:
    std::vector<Program> programs_;
    std::function<void(const Program&, For)> use_;
};

#ifdef RB_PSP
// A console in Settings > "Play with".
struct PlayConsole {
    std::string slug, name;
    std::vector<Program> programs = {};  // that are installed for it
    std::string set = {};                // see PlayChoices::of
    std::string gone = {};               // the name of the set program, when it isn't one of those
};
// It waits until fill.
class PlaySettingsPage final : public OwnPage {
public:
    PlaySettingsPage(std::string_view drive, std::function<void(const PlayConsole&)> choose);
    // Only those are shown for which there is something to choose, or that have a setting. homeLoaded: whether these are all.
    void fill(std::vector<PlayConsole>, bool homeLoaded);
    void set(const std::string& slug, const std::string& id);

    Keys keys() const override { return consoles_.empty() ? Keys() : Keys{{Key::Ok, "Change"}}; }
    Action press(Key) override;

private:
    void list();

    std::vector<PlayConsole> consoles_;
    std::function<void(const PlayConsole&)> choose_;
    bool homeLoaded_ = true;
};

// The programs for one of them.
class PickProgramPage final : public OwnPage {
public:
    PickProgramPage(const PlayConsole&, std::function<void(const std::string& id)> pick);

    Keys keys() const override { return {{Key::Ok, "Choose"}}; }
    Action press(Key) override;

private:
    std::vector<std::string> ids_;  // one for each row
    std::function<void(const std::string&)> pick_;
};
#endif

}  // namespace rb
