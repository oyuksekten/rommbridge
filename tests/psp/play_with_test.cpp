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
    CHECK(text && !first.to_write() && !first.changed() && rb::write_play_choices(files, *text));
    first.not_written();
    CHECK(first.to_write() == text);
    PlayChoices second;
    second.take(rb::read_play_choices(files).value());
    CHECK(second.of("gba") == "core gpsp" && second.of("gb") == "gbadhoc" && second.of("snes").empty() && !second.changed());
    CHECK((second.consoles() == Strings{"gb", "gba"}));
}

TEST(damaged_settings) {
    const std::string first = "play with 1\n";
    for (const std::string& bad : {std::string(), first, std::string("gba\tcore gpsp\n"), std::string("play with 2\ngba\tcore gpsp\n"), first + "gba\tcore gps",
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
    const auto use = [&](const Program& program, bool always) { used = program.id + (always ? " always" : ""); };
    rb::PlayWithPage page("Alpha", {.programs = {adhoc, gpsp, mgba}}, "", use);
    CHECK(page.page().title == "Alpha" && page.page().detail == "Play with" && page.page().message.empty() && page.page().cursor == 0);
    CHECK((details(page) == Strings{"GBAdhoc: ", "RetroArch: gpSP: ", "RetroArch: mGBA: Can turn the PSP off"}));
    press(page, Key::Ok);
    CHECK(used == "gbadhoc");
    page.move(1);
    press(page, Key::Select);
    CHECK(used == "core gpsp always");
    used.clear();
    press(page, Key::Search);
    CHECK(used.empty());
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
