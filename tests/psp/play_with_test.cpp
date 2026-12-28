// What the player has set for "Play with": its file and its pages.
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/console.hpp"
#include "../../core/source/play_with.hpp"

using rb::Key;
using rb::PlayChoices;
using rb::PlayConsole;
using rb::Program;
using Strings = std::vector<std::string>;

namespace {

const std::string file = rb::data_folder() + "/play-with.txt";

Program a_program(const std::string& id, const std::string& name, bool risky = false) { return {.id = id, .name = name, .risky = risky}; }
const Program adhoc = a_program("gbadhoc", "GBAdhoc"), gpsp = a_program("core gpsp", "RetroArch: gpSP"), mgba = a_program("core mgba", "RetroArch: mGBA", true);

Strings details(const rb::OwnPage& page) {
    Strings all;
    for (const rb::Row& row : page.page().rows) all.push_back(row.text + ": " + row.detail);
    return all;
}
void press(rb::OwnPage& page, Key key) {
    if (const auto action = page.press(key)) action();
}

}  // namespace

TEST(settings_come_back) {
    MemoryFiles files;
    PlayChoices first;
    CHECK(!first.known() && first.of("gba").empty());
    first.take(rb::read_play_choices(files).value());
    CHECK(first.known() && !first.to_write());
    first.choose("gba", "core gpsp");
    first.choose("gb", "gbadhoc");
    first.choose("snes", "core snes9x2005_plus");
    first.choose("snes", "");
    const auto text = first.to_write();
    CHECK(text && first.to_write() == text && first.changed() && rb::write_play_choices(files, *text));
    first.written(first.version());
    CHECK(!first.changed() && !first.to_write());
    PlayChoices second;
    second.take(rb::read_play_choices(files).value());
    CHECK(second.of("gba") == "core gpsp" && second.of("gb") == "gbadhoc" && second.of("snes").empty() && !second.changed());
    CHECK((second.consoles() == Strings{"gb", "gba"}));
}

TEST(damaged_settings) {
    const std::string first = "play with 1\n";
    for (const std::string& bad : {std::string(), first, std::string("gba\tcore gpsp\n"), std::string("play with 2\ngba\tcore gpsp\n"), std::string("play with 3\ngba\tcore gpsp\n"), first + "gba\tcore gps",
                                   first + "gba\t\n", first + "gba\n", first + "gba\tsomething\n", first + "gba\tcore \n", first + "gba\tcore a\x01\n",
                                   first + "gba\tcore " + std::string(200, 'x') + "\n", first + "psp\tcore gpsp\n", first + "\tcore gpsp\n",
                                   std::string(20'000, '\0')}) {
        MemoryFiles files;
        files.files[file] = {bad, bad.size(), true};
        PlayChoices choices;
        choices.take(rb::read_play_choices(files).value());
        CHECK(choices.known() && choices.consoles().empty() && !choices.changed());
    }
    // The others stay.
    PlayChoices choices;
    choices.take(first + "gba\t?\ngb\tgbadhoc\nnes\tcore fce");
    CHECK((choices.consoles() == Strings{"gb"}));
}

TEST(single_games) {
    MemoryFiles files;
    PlayChoices first;
    first.take("");
    first.choose("gba", "gbadhoc");
    first.choose_for_game({"home:7", "core gpsp", "RetroArch: gpSP"});
    first.choose_for_game({"away:7", "core mgba", "RetroArch: mGBA"});
    first.choose_for_game({"own:ms0:/roms/gba/\u00e7a.gba", "gbadhoc", "GBAdhoc"});
    CHECK(first.of_game("home:7")->id == "core gpsp" && first.of_game("away:7")->id == "core mgba" && !first.of_game("home:8"));
    first.choose_for_game({"home:7", "core mgba", "RetroArch: mGBA"});
    first.choose_for_game({.game = "home:8"});
    CHECK(rb::write_play_choices(files, first.to_write().value()));
    PlayChoices second;
    second.take(rb::read_play_choices(files).value());
    CHECK(second.games() == first.games() && second.games().size() == 3 && second.of("gba") == "gbadhoc" && second.consoles() == Strings{"gba"});
    CHECK(second.of_game("home:7")->name == "RetroArch: mGBA" && !second.changed());
    second.choose_for_game({.game = "home:7"});
    CHECK(!second.of_game("home:7") && second.changed() && !second.to_write()->contains("home:7"));
    second.written(second.version());
    second.choose_for_game({.game = "home:7"});
    CHECK(!second.changed());
}

TEST(damaged_settings_of_games) {
    const std::string first = "play with 1\n", good = "home:7\tcore gpsp\tRetroArch: gpSP\n";
    for (const std::string& bad : {std::string("home:7\tcore gpsp\tRetroArch"), std::string("home:7\tcore gpsp\t\n"), std::string("home:7\tcore gpsp\n"),
                                   std::string("home:7\tnothing\tRetroArch: gpSP\n"), std::string("gba\tcore gpsp\tRetroArch: gpSP\n"),
                                   std::string("home:7\tcore gpsp\ta\tb\n"), std::string("\tcore gpsp\tRetroArch: gpSP\n")}) {
        PlayChoices choices;
        choices.take(first + "own:a\tgbadhoc\tGBAdhoc\n" + bad);
        CHECK(choices.games().size() == 1 && choices.of_game("own:a") && choices.consoles().empty());
    }
    PlayChoices twice;
    twice.take(first + good + good);
    CHECK(twice.games().size() == 1);
}

// What was chosen or taken away before the file could be read counts, and the rest of the file stays.
TEST(games_that_were_set_before_the_file_was_read) {
    PlayChoices choices;
    choices.choose_for_game({"home:1", "gbadhoc", "GBAdhoc"});
    choices.choose_for_game({.game = "home:2"});
    CHECK(!choices.of_game("home:2") && !choices.to_write());
    choices.take("play with 1\nhome:1\tcore gpsp\tA\nhome:2\tcore gpsp\tB\nhome:3\tcore gpsp\tC\n");
    CHECK(choices.of_game("home:1")->id == "gbadhoc" && !choices.of_game("home:2") && choices.of_game("home:3") && choices.games().size() == 2);
    CHECK(choices.to_write().has_value());
}

TEST(only_so_many_games) {
    PlayChoices choices;
    choices.take("");
    for (size_t i = 0; i < PlayChoices::mostGames; ++i) CHECK(choices.choose_for_game({"home:" + std::to_string(i), "gbadhoc", "GBAdhoc"}).empty());
    choices.written(choices.version());
    CHECK(choices.choose_for_game({"home:900", "gbadhoc", "GBAdhoc"}) == "There is no room for more games with their own emulator. Take one back first.");
    CHECK(!choices.changed() && choices.games().size() == PlayChoices::mostGames && choices.of_game("home:0") && !choices.of_game("home:900"));
    CHECK(choices.choose_for_game({"home:3", "core mgba", "RetroArch: mGBA"}).empty() && choices.of_game("home:3")->id == "core mgba");
    CHECK(choices.choose_for_game({.game = "home:4"}).empty() && choices.choose_for_game({"home:900", "gbadhoc", "GBAdhoc"}).empty());
    // One that turns out to be RomM's takes no more room.
    choices.choose_for_game({.game = "home:5"});
    choices.choose_for_game({"own:a", "gbadhoc", "GBAdhoc"});
    choices.join("own:a", "home:5", "gba");
    CHECK(choices.of_game("home:5") && !choices.of_game("own:a") && choices.games().size() == PlayChoices::mostGames);
    // However long their names are, the file can be read again.
    MemoryFiles files;
    PlayChoices large;
    large.take("");
    for (int i = 0; i < 400; ++i) large.choose_for_game({"own:" + std::to_string(i) + std::string(400, 'x'), "gbadhoc", "GBAdhoc"});
    CHECK(large.games().size() < 400 && large.games().size() > 100 && rb::write_play_choices(files, large.to_write().value()));
    PlayChoices after;
    after.take(rb::read_play_choices(files).value());
    CHECK(after.games() == large.games());
}

TEST(a_game_that_turned_out_to_be_romms) {
    PlayChoices choices;
    choices.take("");
    choices.choose_for_game({"own:a", "gbadhoc", "GBAdhoc"});
    choices.choose_for_game({"own:b", "gbadhoc", "GBAdhoc"});
    choices.choose_for_game({"home:2", "core mgba", "RetroArch: mGBA"});
    choices.join("own:a", "home:1", "");
    choices.join("own:b", "home:2", "");
    choices.join("own:c", "home:3", "");
    CHECK(choices.games().size() == 2 && choices.of_game("home:1")->id == "gbadhoc" && choices.of_game("home:2")->id == "core mgba");
}

// A folder can hold the games of two consoles, and the file said another one than RomM does.
TEST(a_game_that_is_of_another_console_in_romm) {
    PlayChoices choices;
    choices.take("");
    choices.choose_for_game({"own:a", "core mgba", "RetroArch: mGBA", "gb"});
    choices.choose_for_game({"home:5", "core gambatte", "RetroArch: Gambatte", "gbc"});
    choices.join("own:a", "home:5", "gbc");
    CHECK(choices.of_game("home:5", "gbc") && choices.of_game("home:5", "gbc")->id == "core gambatte" && choices.of_game("own:a", "gb"));
    // What stands there for a game that is gone makes room.
    choices.choose_for_game({"home:6", "core gpsp", "RetroArch: gpSP", "gba"});
    choices.join("own:a", "home:6", "gb");
    CHECK(choices.of_game("home:6", "gb") && choices.of_game("home:6", "gb")->id == "core mgba" && !choices.of_game("own:a"));
}

// Chosen in several runs of the app before the file could be read: together they are never more than what can be read again.
TEST(what_was_chosen_before_the_file_was_read_has_its_limits_too) {
    MemoryFiles files;
    for (int run = 0; run < 12; ++run) {
        PlayChoices choices;
        const std::string game = "home:" + std::to_string(run);
        CHECK(choices.choose_for_game({game, "core long", std::string(60 << 10, 'x'), "gba"}).empty());
        if (run == 0) choices.choose("gba", "gbadhoc");
        choices.take(rb::read_play_choices(files).value());
        CHECK(choices.of("gba") == "gbadhoc" && choices.of_game("home:0") && choices.games().size() == 1);
        if (const std::optional<std::string> text = choices.to_write()) CHECK(rb::write_play_choices(files, *text));
    }
    PlayChoices many;
    for (size_t i = 0; i < 20; ++i) many.choose_for_game({"home:" + std::to_string(900 + i), "gbadhoc", "GBAdhoc"});
    std::string full = "play with 1\n";
    for (size_t i = 0; i < PlayChoices::mostGames - 5; ++i) full += "home:" + std::to_string(i) + "\tgbadhoc\tGBAdhoc\n";
    many.take(full);
    CHECK(many.games().size() == PlayChoices::mostGames && many.of_game("home:0") && many.of_game("home:904") && !many.of_game("home:905"));
}

// The number of a game that the server doesn't have any more, given to one of another console.
TEST(the_same_number_on_another_console) {
    MemoryFiles files;
    PlayChoices choices;
    choices.take("");
    choices.choose_for_game({"home:7", "core gpsp", "RetroArch: gpSP", "gba"});
    choices.choose_for_game({"own:a", "gbadhoc", "GBAdhoc", "gba"});
    CHECK(rb::write_play_choices(files, choices.to_write().value()));
    PlayChoices after;
    after.take(rb::read_play_choices(files).value());
    CHECK(after.games() == choices.games() && after.of_game("home:7", "gba") && after.of_game("home:7") && !after.of_game("home:7", "snes"));
    after.join("own:a", "home:7", "gba");
    CHECK(after.games().size() == 1 && after.of_game("home:7", "gba")->id == "core gpsp");
    after.choose_for_game({"home:7", "core snes9x", "RetroArch: Snes9x", "snes"});
    CHECK(after.games().size() == 1 && after.of_game("home:7", "snes") && !after.of_game("home:7", "gba"));
}

// Whatever is damaged, none of it counts: a line that still looks right can be about another game.
TEST(a_damaged_file_counts_as_none) {
    MemoryFiles files;
    PlayChoices choices;
    choices.take("");
    choices.choose("gba", "gbadhoc");
    choices.choose_for_game({"home:17", "core gpsp", "RetroArch: gpSP", "gba"});
    choices.choose_for_game({"home:18", "core gpsp", "RetroArch: gpSP", "gba"});
    const std::string good = choices.to_write().value();
    const auto none = [&](const std::string& bad) {
        files.files[file] = {bad, bad.size(), true};
        PlayChoices read;
        read.take(rb::read_play_choices(files).value());
        CHECK(read.known() && read.games().empty() && read.consoles().empty());
    };
    for (size_t at = 0; at < good.size(); ++at) {
        std::string bad = good;
        bad[at] ^= 1;
        none(bad);
        none(good.substr(0, at));
    }
    none(good + "gb\tgbadhoc\n");
    std::string older = good;  // the version of the one without a sum
    older[older.find('2')] = '1';
    none(older);
    // Only a part of it could be read: nobody knows the rest, so it isn't written over.
    files.files[file] = {good, good.size(), true};
    files.shortReads = 20;
    CHECK(!rb::read_play_choices(files));
}

// Nobody knows what the file says, so it isn't written over.
TEST(settings_that_cannot_be_read) {
    MemoryFiles files;
    files.failAt = 1;
    CHECK(!rb::read_play_choices(files));
    PlayChoices choices;
    choices.choose("gba", "gbadhoc");
    CHECK(choices.of("gba") == "gbadhoc" && choices.changed() && !choices.to_write());
    choices.take("play with 1\ngba\tcore gpsp\ngb\tcore mgba\n");
    CHECK(choices.of("gba") == "gbadhoc" && choices.of("gb") == "core mgba" && choices.to_write()->contains("gb\tcore mgba\n"));
}

TEST(the_page_before_a_game) {
    std::string used;
    using For = rb::PlayWithPage::For;
    const auto use = [&](const Program& program, For what) { used = program.id + (what == For::Console ? " always" : what == For::Game ? " this game" : ""); };
    rb::PlayWithPage page("Alpha", {.programs = {adhoc, gpsp, mgba}}, "", use);
    CHECK(page.page().title == "Alpha" && page.page().detail == "Play with" && page.page().message.empty() && page.page().cursor == 0);
    CHECK((details(page) == Strings{"GBAdhoc: ", "RetroArch: gpSP: ", "RetroArch: mGBA: Can turn the PSP off"}));
    press(page, Key::Ok);
    CHECK(used == "gbadhoc");
    page.move(1);
    press(page, Key::Select);
    CHECK(used == "core gpsp always");
    used.clear();
    press(page, Key::Sort);
    CHECK(used.empty());
    press(page, Key::Search);
    CHECK(used == "core gpsp this game" && page.keys().size() == 3 && page.keys().back().second == "Always for this game");
    CHECK(rb::PlayWithPage("Alpha", {.programs = {gpsp}, .gone = "RetroArch: VBA"}, "core vba", use).page().message == "RetroArch: VBA isn't there now.");
    CHECK(rb::PlayWithPage("Alpha", {.programs = {gpsp}, .others = {adhoc}}, "gbadhoc", use).page().message == "GBAdhoc can't open this file.");
}

TEST(the_page_in_settings) {
    std::string chosen;
    rb::PlaySettingsPage page("ms0:", [&](const PlayConsole& console) { chosen = console.slug; });
    CHECK(page.waiting() && page.keys().empty() && !page.press(Key::Ok));
    page.fill({{"gb", "Game Boy", {adhoc, mgba}, ""},
               {"gba", "Game Boy Advance", {adhoc, gpsp}, "core gpsp"},
               {"nes", "NES", {gpsp}, ""},
               {"snes", "SNES", {}, "core snes9x2005", "RetroArch: Snes9x 2005"},
               {"gbc", "Game Boy Color", {mgba}, ""},
               {"lynx", "Lynx", {}, ""}},
              true);
    CHECK(!page.waiting());
    CHECK((details(page) == Strings{"Game Boy: Ask each time", "Game Boy Advance: RetroArch: gpSP", "SNES: RetroArch: Snes9x 2005, isn't there",
                                    "Game Boy Color: Ask each time"}));
    page.move(1);
    press(page, Key::Ok);
    CHECK(chosen == "gba");
    page.set("gba", "gbadhoc");
    CHECK(details(page)[1] == "Game Boy Advance: GBAdhoc" && page.page().cursor == 1);
    page.set("snes", "");
    CHECK(details(page).size() == 3);
    page.fill({}, true);
    CHECK(page.page().rows.empty() && page.page().message == "No console has more than one program to choose from." && page.keys().empty());
    page.fill({}, false);
    CHECK(page.page().message == "Your consoles aren't loaded yet. Open Home first.");
    // One that has a setting is there all the same, until it has none.
    page.fill({{"snes", "SNES", {}, "gbadhoc", "GBAdhoc"}}, false);
    CHECK(page.page().rows.size() == 1 && page.page().message == "The program that Play starts a console's games with.");
    page.set("snes", "");
    CHECK(page.page().message == "Your consoles aren't loaded yet. Open Home first.");
}

TEST(the_programs_of_one_console) {
    std::string picked = "nothing";
    const auto pick = [&](const std::string& id) { picked = id; };
    rb::PickProgramPage page({"gba", "Game Boy Advance", {adhoc, mgba}, "core mgba"}, pick);
    CHECK((details(page) == Strings{"Ask each time: ", "GBAdhoc: ", "RetroArch: mGBA: Can turn the PSP off"}) && page.page().cursor == 2);
    press(page, Key::Ok);
    CHECK(picked == "core mgba");
    page.move(-1);
    page.move(-1);
    press(page, Key::Ok);
    CHECK(picked.empty());
    const rb::PickProgramPage gone({"gba", "Game Boy Advance", {adhoc}, "core gpsp", "RetroArch: gpSP"}, pick);
    CHECK(gone.page().cursor == 0 && gone.page().message == "RetroArch: gpSP isn't there now.");
}

TEST_MAIN
