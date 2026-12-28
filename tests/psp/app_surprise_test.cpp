// "Surprise me", the first row of My games. All names are made up.
#include "../short_memory.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

const std::string surpriseRow = "Surprise me";

struct Lucky : Psp {
    explicit Lucky(std::initializer_list<const char*> here = {"Alpha", "Beta", "Gamma"}) {
        startsGames = true;
        extraMemoryOff = [] { return false; };
        for (Game& game : site.games) game.files[0].size = 40'000;
        for (const char* name : here) put(std::string("ms0:/ISO/") + name + ".iso", an_iso("", 40'000));
        start();
        open_platform("PSP").press(Key::Back);
        open_mine();
    }
    Lucky& open_mine() {
        while (view().kind != Kind::Home) press(Key::Back);
        open_platform("My games");
        CHECK(view().title == "My games" && view().kind == Kind::Library);
        return *this;
    }
    Strings names() const {
        Strings all;
        for (const Cell& cell : view().cells) all.push_back(cell.name);
        return all;
    }
    std::string at_cursor() const { return view().cells.at(static_cast<size_t>(view().cursor)).name; }
    // X on the row, and back. Which game it was.
    std::string surprise() {
        CHECK(at_cursor() == surpriseRow);
        press(Key::Ok);
        CHECK(view().kind == Kind::Game);
        const std::string name = view().title;
        CHECK(view().cells.at(0).name == name);
        press(Key::Back);
        return name;
    }
};

}  // namespace

TEST(the_first_row_of_my_games) {
    Lucky psp;
    CHECK(psp.names() == Strings({surpriseRow, "Alpha", "Beta", "Gamma"}) && psp.view().detail == "3 games");
    // The list begins as before: on the first game.
    CHECK(psp.at_cursor() == "Alpha" && psp.view().first == 0);
    psp.press(Key::Up);
    CHECK(psp.at_cursor() == surpriseRow && label(psp.view(), Key::Ok) == "Open" && label(psp.view(), Key::Select).empty());
    CHECK(!psp.view().cells[0].onThisPs3 && !psp.view().cells[0].favourite && psp.view().cells[0].size.empty() && psp.view().cells[0].loaded);
    psp.press(Key::Select);
    CHECK(!psp.view().cells[0].selected && psp.view().bar.empty());
}

TEST(each_time_another_game) {
    Lucky psp;
    psp.press(Key::Up);
    std::set<std::string> all;
    std::string last;
    for (int i = 0; i < 40; ++i) {
        const std::string name = psp.surprise();
        CHECK(name != last);
        all.insert(last = name);
    }
    CHECK(all.size() == 3);
    // It is the game's own page, with Play.
    psp.press(Key::Ok);
    CHECK(psp.view().rows.at(0).text == "Play");
}

TEST(only_from_what_the_list_shows) {
    Lucky psp({"Alpha", "Beta", "Gamma"});
    psp.press(Key::Search).type("a");
    CHECK(psp.names().front() == surpriseRow);
    psp.press(Key::Search).type("Bet");
    CHECK(psp.names() == Strings({"Beta"}) && psp.view().detail == "1 game");
    psp.press(Key::Search).type("m");
    CHECK(psp.names() == Strings({"Gamma"}));
}

TEST(it_opens_only_what_the_list_shows) {
    Lucky psp({"Alpha", "Beta", "Gamma", "Betamax"});
    psp.press(Key::Search).type("Bet");
    CHECK(psp.names() == Strings({surpriseRow, "Beta", "Betamax"}));
    psp.press(Key::Up);
    std::string last = psp.surprise();
    for (int i = 0; i < 12; ++i) {
        const std::string name = psp.surprise();
        CHECK(name == (last == "Beta" ? "Betamax" : "Beta"));
        last = name;
    }
}
// Only a game whose page was open counts as the last one.
TEST(no_memory_for_the_page) {
    Lucky psp({"Alpha", "Beta"});
    psp.press(Key::Up);
    std::string last = psp.surprise();
    int failed = 0;
    for (int good = 0; good < 2000; ++good) {
        try {
            const ShortMemory memory(good);
            psp.app->key(Key::Ok);
        } catch (const std::bad_alloc&) {  // the shell goes on without the key
        }
        if (psp.view().kind == Kind::Game) {
            CHECK(psp.view().title != last);
            last = psp.view().title;
            psp.settle();
            psp.press(Key::Back);
        } else {
            ++failed;
        }
        const std::string name = psp.surprise();
        CHECK(name != last);
        last = name;
        if (!ShortMemory::failed()) break;
    }
    CHECK(failed > 3);
}
// Its console's list tells later that a game on the stick is one of RomM's.
TEST(a_game_that_becomes_romms_is_still_the_last_one) {
    for (int before = 1; before <= 8; ++before) {
        Lucky psp({});
        psp.put("ms0:/ROMs/snes/Kid.sfc", std::string(500, 'k'));
        psp.put("ms0:/ROMs/snes/Other.sfc", std::string(500, 'o'));
        psp.add("The Kid", 500, "snes", ".sfc");
        psp.site.games.back().files[0].name = "Kid.sfc";
        psp.app->hold("sleep");
        psp.app->hold("");
        psp.pass(30);
        psp.open_mine();
        CHECK(psp.names() == Strings({surpriseRow, "Kid", "Other"}));
        psp.press(Key::Up);
        int picked = 0;
        while (psp.surprise() != "Kid" || ++picked < before) {}
        psp.press(Key::Back).open_platform("Super Nintendo").press(Key::Back);
        psp.open_mine();
        CHECK(psp.names() == Strings({surpriseRow, "Other", "The Kid"}));
        psp.press(Key::Up);
        CHECK(psp.at_cursor() == surpriseRow && psp.surprise() == "Other");
    }
}

TEST(not_with_fewer_than_two_games) {
    Lucky psp({"Beta"});
    CHECK(psp.names() == Strings({"Beta"}) && psp.at_cursor() == "Beta");
    Lucky none({});
    CHECK(none.names().empty());
}

TEST(not_in_favourites_nor_in_a_library) {
    Lucky psp;
    for (const char* name : {"Alpha", "Beta"}) {
        psp.to_game(name).press(Key::Ok);
        psp.press({Key::Select, Key::Back});
    }
    while (psp.view().kind != Kind::Home) psp.press(Key::Back);
    psp.open_platform("Favourites");
    CHECK(psp.names() == Strings({"Alpha", "Beta"}));
    psp.press(Key::Back).open_platform("PSP");
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Gamma"}));
}

// L and R, and left and right with the list by name.
TEST(the_letters_count_the_row) {
    Lucky psp;
    psp.sort_by("Name");
    CHECK(psp.view().letters == "ABG" && psp.at_cursor() == "Alpha");
    psp.press(Key::Right);
    CHECK(psp.at_cursor() == "Beta" && psp.view().letter == 'B');
    psp.press({Key::Left, Key::Up});
    CHECK(psp.at_cursor() == surpriseRow && psp.view().letter == 0);
    psp.press(Key::Right);
    CHECK(psp.at_cursor() == "Alpha");
}

// The games go while the list is open, and the row with them.
TEST(the_row_goes_with_the_games) {
    Lucky psp;
    psp.press(Key::Up);
    for (const char* name : {"Alpha", "Beta"}) psp.files.files.erase(std::string("ms0:/ISO/") + name + ".iso");
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(15);
    CHECK(psp.names() == Strings({"Gamma"}));
    for (const char* name : {"Alpha", "Beta"}) psp.put(std::string("ms0:/ISO/") + name + ".iso", an_iso("", 40'000));
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(30);
    CHECK(psp.names().size() == 4 && psp.names().front() == surpriseRow && psp.at_cursor() == "Gamma");
}

TEST_MAIN
