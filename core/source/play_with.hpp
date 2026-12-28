// Which program starts a retro game: what the player has set for each console, with its file, the page that Play asks with,
// and those in Settings. All but the file's reading and writing needs App's lock.
#pragma once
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

// The settings, by the console's slug. Without one Play asks.
class PlayChoices {
public:
    // The id of a program, or an empty text.
    std::string of(const std::string& slug) const;
    void choose(const std::string& slug, std::string id);  // an empty id: ask each time
    std::vector<std::string> consoles() const;             // that have a setting

    // Whether it is known what the file says. Until then nothing is written, so that nothing in it gets lost.
    bool known() const { return known_; }
    // What the player has chosen since stays. Anything that isn't a setting counts as none.
    void take(std::string_view file);
    // What is to be written, once.
    bool changed() const { return toWrite_; }
    std::optional<std::string> to_write();
    void not_written() { toWrite_ = true; }

private:
    std::map<std::string, std::string> chosen_;
    bool known_ = false, toWrite_ = false;
};
// For jobs. Nothing when the file can't be read now.
std::optional<std::string> read_play_choices(Files&);
bool write_play_choices(Files&, const std::string&);

// "Play with", before a game starts.
class PlayWithPage final : public OwnPage {
public:
    // set: the program of the setting, when that can't start the game. use: always is for "Always use this one".
    PlayWithPage(const std::string& game, Programs, const std::string& set, std::function<void(const Program&, bool always)> use);

    Keys keys() const override { return {{Key::Ok, "Play"}, {Key::Select, "Always use this one"}}; }
    Action press(Key) override;

private:
    std::vector<Program> programs_;
    std::function<void(const Program&, bool)> use_;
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
