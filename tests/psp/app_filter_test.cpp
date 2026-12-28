// "Sort and filter" in the whole app: what the server is asked, and what the PSP finds out itself.
#include "shelf.hpp"

// ---- What the server looks after

TEST(each_filter_of_the_server) {
    struct One {
        const char *row, *value, *asked, *text;
        std::function<bool(int)> which;
    };
    const std::vector<One> all = {
        {"Genre", "Role-playing (RPG)", "&genres=Role-playing%20%28RPG%29", "Role-playing (RPG): 20 games", [](int i) { return i % 3 == 0; }},
        {"Players", "1-2", "&player_counts=1-2", "1-2 players: 12 games", [](int i) { return i % 5 == 0; }},
        {"Region", "Türkiye", "&regions=T%C3%BCrkiye", "Türkiye: 30 games", [](int i) { return i % 2 == 1; }},
        {"Favourites in RomM", "", "&favorite=true", "Favourites in RomM: 6 games", [](int i) { return i % 10 == 0; }},
    };
    for (const One& one : all) {
        Shelf psp;
        psp.begin().filter().set(one.row, one.value);
        const int asked = psp.site.count("/api/roms?");
        CHECK(psp.view().title == page && label(psp.view(), Key::Back) == "Show the games");
        psp.show();
        CHECK(psp.site.count("/api/roms?") > asked && has(psp.last(orders), one.asked) && has(psp.last(orders), "&platform_ids=10"));
        CHECK(psp.view().detail == one.text && psp.view().title == "PSP" && psp.view().bar.empty());
        CHECK(psp.names() == some(60, one.which));
        CHECK(!psp.view().letters.empty());
    }
}

TEST(several_at_once_and_clearing) {
    Shelf psp;
    psp.begin().filter().set("Genre", "Puzzle").set("Region", "Europe").set("Players", "1-2").set("On this PSP").set("On this PSP").show();
    CHECK(psp.view().detail == "Not on this PSP, Puzzle, 1-2 players, Europe: 2 games");
    CHECK((psp.names() == Strings{"A000", "D030"}));
    const std::string asked = psp.last(orders);
    CHECK(has(asked, "&genres=Puzzle") && has(asked, "&regions=Europe") && has(asked, "&player_counts=1-2"));
    // All that is on shows on the page, and going back without a change asks for nothing.
    psp.filter();
    CHECK(row(psp.view(), "Genre").detail == "Puzzle" && row(psp.view(), "On this PSP").detail == "No" && label(psp.view(), Key::Back) == "Back");
    const size_t requests = psp.site.asked.size();
    psp.show();
    CHECK(psp.site.asked.size() == requests);
    // The whole list is saved, so it is there without the server.
    psp.site.nets[origin] = rb::Net::Offline;
    psp.filter().set("Clear filters").show();
    CHECK(psp.view().total == 60 && psp.view().detail == "60 games" && psp.view().cells.at(0).name == "A000");
}

TEST(no_match) {
    Shelf psp;
    psp.begin().filter().set("Genre", "Action").set("Favourites in RomM").set("Region", "Türkiye").show();
    CHECK(psp.view().total == 0 && has(psp.view().message, noMatch) && has(psp.view().message, "Hold SELECT") && !psp.view().waiting);
    CHECK(psp.view().detail == "Action, Türkiye, Favourites in RomM: 0 games" && psp.ok() == "Clear filters");
    psp.press(Key::Ok);
    CHECK(psp.view().total == 60 && psp.view().detail == "60 games");
    psp.filter();
    CHECK(row(psp.view(), "Genre").detail == "Any");
    CHECK(row(psp.go_to("Favourites in RomM").view(), "Favourites in RomM").detail == "Off");
}

TEST(a_search_within_a_filter) {
    Shelf psp;
    psp.begin().filter().set("Genre", "Puzzle").show();
    psp.press(Key::Search).type("B0");
    CHECK((psp.names() == Strings{"B012", "B015", "B018"}) && psp.view().detail == "Puzzle: 3 games" && psp.view().title == "Search: B0");
    CHECK(has(psp.last(orders), "&search_term=B0") && has(psp.last(orders), "&genres=Puzzle"));
    // Changing the filter keeps the search, and clearing it too.
    psp.filter().set("Genre", "Action").show();
    CHECK(psp.view().total == 7 && psp.view().title == "Search: B0");
    psp.filter().set("Region", "Türkiye").set("Favourites in RomM").show();
    CHECK(psp.view().total == 0 && psp.ok() == "Clear filters");
    psp.press(Key::Ok);
    CHECK(psp.view().total == 10 && psp.view().title == "Search: B0" && psp.view().detail == "10 games");
    psp.press(Key::Back);
    CHECK(psp.view().total == 60 && psp.view().title == "PSP");
}

TEST(leaving_the_search_goes_back_to_the_filter) {
    Shelf psp;
    psp.begin().filter().set("Genre", "Puzzle").show();
    psp.press(Key::Search).type("B0").press(Key::Back);
    CHECK(psp.view().detail == "Puzzle: 20 games" && psp.view().title == "PSP");
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Home);
}

TEST(letters_within_a_filter) {
    for (const bool local : {false, true}) {
        Shelf psp;
        for (int i = 0; i < 60; ++i)
            if (i % 10 == 7 && i != 27) psp.put_on_stick({i});
        psp.begin().filter();
        if (local) psp.set("On this PSP");
        else psp.set("Favourites in RomM");
        psp.show();
        CHECK(psp.view().letters == (local ? "ABDEF" : "ABCDEF"));
        psp.press({Key::Right, Key::Right});
        CHECK(psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).name == (local ? "D037" : "C020"));
        psp.press(Key::Left);
        CHECK(psp.view().letter == 'B');
    }
}

TEST(nothing_of_a_filtered_list_is_saved) {
    Shelf psp;
    psp.begin();
    const auto before = psp.lists();
    psp.filter().set("Genre", "Puzzle").show();
    psp.names();
    psp.press(Key::Search).type("B0");
    psp.names();
    psp.filter().set("On this PSP").set("On this PSP").show();
    CHECK(psp.lists() == before);
    psp.press({Key::Back, Key::Back});
    // Also with a changed game, which the list shows.
    psp.site.games.at(0).name = "A000 new";
    psp.site.games.at(0).changed = "2026-05-02T03:04:05+00:00";
    psp.open_library();
    CHECK(psp.names().at(0) == "A000 new" && psp.lists() == before);
    // The whole list notices it when it opens.
    psp.filter().set("Clear filters").show();
    CHECK(psp.view().total == 60 && psp.lists() != before);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    psp.open_library();
    const Strings all = psp.names();
    CHECK(all.size() == 60 && all.at(0) == "A000 new" && all.at(59) == "F059");
}

TEST(each_console_has_its_own_until_the_app_closes) {
    Shelf psp;
    psp.begin().filter().set("Genre", "Puzzle").set("On this PSP").set("On this PSP").set("Sort by", "Name Z-A").show();
    CHECK(psp.view().total == 20 && psp.view().cells.at(0).name == "F057");
    psp.press(Key::Back);
    psp.open_library("Super Nintendo");
    CHECK(psp.view().detail == "1 game" && psp.view().total == 1);
    psp.filter();
    CHECK(row(psp.view(), "Genre").detail == "Any" && row(psp.view(), "Sort by").detail == "Name Z-A");
    psp.set("Genre", "Racing").show().press(Key::Back);
    psp.open_library();
    CHECK(psp.view().detail == "Not on this PSP, Puzzle: 20 games");
    psp.press(Key::Back);
    // A search over all consoles has only an order.
    psp.press(Key::Search).type("O");
    CHECK(psp.view().total == 1 && psp.view().detail == "1 game");
    psp.press(Key::Sort);
    CHECK(psp.view().kind == Kind::Card);
    psp.press({Key::Back, Key::Back});
    psp.start();
    psp.open_library();
    CHECK(psp.view().detail == "60 games" && psp.view().total == 60);
}

TEST(a_server_without_the_values) {
    Shelf psp;
    psp.site.filterValues = false;
    psp.begin().filter();
    CHECK((psp.row_texts() == Strings{"Sort by", "On this PSP", "Fits in the free space", "Favourites", "Favourites in RomM", "Clear filters"}));
    psp.set("Favourites in RomM").show();
    CHECK(psp.view().total == 6);
    // It isn't asked for them again while the console is open.
    const int asked = psp.site.count("filter-values");
    psp.filter().show();
    CHECK(asked == 1 && psp.site.count("filter-values") == 1);
    // One that doesn't answer is.
    Shelf other;
    other.begin();
    other.site.nets[origin + "/api/roms/filter-values"] = rb::Net::Offline;
    other.filter();
    CHECK(other.view().rows.size() == 6);
    other.show();
    other.site.nets.clear();
    other.filter();
    CHECK(other.view().rows.size() == 7 && other.view().total == 9 && row(other.view(), "Region").detail == "Any");
}

TEST(without_the_server) {
    Shelf psp;
    psp.begin().filter().set("Genre", "Puzzle");
    psp.site.nets[origin] = rb::Net::Offline;
    psp.show();
    CHECK(has(psp.view().message, "This filter needs the server.") && !psp.view().waiting && psp.view().total <= 0);
    CHECK(psp.ok() == "Try again" && label(psp.view(), Key::Select) == "Clear filters");
    psp.press(Key::Select);
    CHECK(psp.view().total == 60 && psp.view().detail == "60 games");
    psp.site.nets.clear();
    psp.filter();
    CHECK(row(psp.view(), "Genre").detail == "Any");
    psp.set("Genre", "Puzzle");
    psp.site.nets[origin] = rb::Net::Offline;
    psp.show();
    psp.site.nets.clear();
    psp.press(Key::Ok);
    CHECK(psp.view().detail == "Puzzle: 20 games");
}

// A RomM that gives the games only page by page.
TEST(a_server_without_orders) {
    Shelf psp;
    psp.site.idIndex = false;
    psp.put_on_stick({3});
    psp.begin().filter().set("Genre", "Puzzle").show();
    CHECK(psp.names() == some(60, [](int i) { return i % 3 == 0; }) && psp.view().detail == "Puzzle: 20 games");
    psp.filter().set("On this PSP").show();
    CHECK(has(psp.view().message, "gives no list of all games") && !psp.view().waiting && psp.ok() == "Clear filters");
    psp.press(Key::Ok);
    CHECK(psp.view().total == 60 && psp.view().message.empty());
}

// ---- What only this PSP knows

TEST(on_this_psp_over_many_pages) {
    for (const bool saved : {true, false}) {
        Shelf psp(330);
        if (!saved) psp.do_not_save();
        psp.put_on_stick({0, 7, 24, 25, 26, 299, 328, 329});
        psp.begin();
        int most = 0;
        psp.filter().set("On this PSP");
        const size_t before = psp.site.asked.size();
        psp.show();
        for (size_t i = before; i < psp.site.asked.size(); ++i) {
            int ids = 0;
            for (size_t at = psp.site.asked[i].url.find(byIds); at != std::string::npos; at = psp.site.asked[i].url.find(byIds, at + 1)) ++ids;
            most = std::max(most, ids);
        }
        CHECK(most <= 25);  // one page of an answer at a time
        CHECK(psp.view().detail == "On this PSP: 8 games" && psp.view().bar.empty());
        for (const Cell& cell : psp.view().cells) CHECK(cell.onThisPs3);
        CHECK((psp.names() == Strings{"A000", "A007", "C024", "C025", "C026", "D299", "G328", "G329"}));
        // The others, without looking at any of them again.
        const int asked = psp.site.count(byIds);
        psp.filter().set("On this PSP");
        psp.app->key(Key::Back);
        psp.work_until([&] { return psp.view().total == 322; });
        CHECK(psp.view().detail == "Not on this PSP: 322 games" && psp.view().bar.empty());
        psp.settle();
        CHECK(psp.view().cells.at(0).name == "A001" && !psp.view().cells.at(0).onThisPs3);
        CHECK(psp.site.count(byIds) - asked <= 4);  // only for what the screen shows
    }
}

// The rule is that of the dot in the list, also for a disc's id.
TEST(the_same_games_as_with_a_dot) {
    Shelf psp;
    psp.site.games.at(3).fsName = psp.site.games.at(3).files.at(0).name = "Something [ABCD-12345].iso";
    psp.serve();
    psp.put("ms0:/ISO/CAT_X/renamed.iso", an_iso("ABCD-12345", 0x9000));
    psp.put_on_stick({40});
    psp.begin();
    Strings dots;
    psp.press(Key::ChangeView);
    for (int i = 0; i < 60; ++i) {
        const View now = psp.view();
        if (const Cell& cell = now.cells.at(static_cast<size_t>(now.cursor)); cell.onThisPs3) dots.push_back(cell.name);
        psp.press(Key::Down);
    }
    psp.filter().set("On this PSP").show();
    CHECK(psp.names() == dots && dots.size() == 2);
}

// Of another console a zip is enough, because Play can start it.
TEST(a_game_that_has_only_its_zip_here) {
    Shelf psp;
    for (const char* name : {"Packed", "Plain", "Away", "Empty"}) psp.add(name, 1000, "snes", ".zip");
    psp.put("ms0:/ROMs/snes/Packed.zip", "zip");
    psp.put("ms0:/ROMs/snes/Plain.sfc", "game");
    psp.put("ms0:/ROMs/snes/Empty.zip", "");
    psp.start();
    psp.open_library("Super Nintendo");
    Strings marked;
    for (const Cell& cell : psp.view().cells)
        if (cell.onThisPs3) marked.push_back(cell.name);
    CHECK((marked == Strings{"Packed", "Plain"}));
    psp.filter().set("On this PSP").show();
    CHECK(psp.view().detail == "On this PSP: 2 games" && psp.names() == marked);
}

TEST(it_shows_what_it_has_found_and_goes_on) {
    Shelf psp(330);
    psp.put_on_stick({2, 30, 31, 200});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    CHECK(psp.view().kind == Kind::Library && psp.view().waiting);
    psp.work_until([&] { return psp.view().total == 1; });
    CHECK(psp.view().cells.at(0).name == "A002" && psp.view().detail == "On this PSP: 1 so far" && psp.view().bar.starts_with("Looked at ") &&
          psp.view().bar.ends_with(" of 330 games") && psp.view().message.empty());
    // A game's page can be opened meanwhile, and the search goes on below it.
    psp.app->key(Key::Ok);
    CHECK(psp.view().kind == Kind::Game && psp.view().title == "A002");
    psp.settle();
    psp.press(Key::Back);
    CHECK(psp.view().total == 4 && psp.view().detail == "On this PSP: 4 games" && psp.view().cursor == 0);
}

TEST(leaving_stops_it) {
    Shelf psp(330);
    psp.do_not_save();
    psp.put_on_stick({2, 200});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return psp.view().total == 1; });
    const int asked = psp.site.count(byIds);
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Home && psp.site.count(byIds) == asked);
}

TEST(nothing_is_here) {
    Shelf psp;
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return has(psp.view().message, "Looked at 25 of 60 games"); });
    CHECK(psp.view().waiting && psp.view().total == 0 && psp.ok().empty());
    psp.app->key(Key::Ok);
    CHECK(psp.view().kind == Kind::Library && psp.view().waiting);
    psp.settle();
    CHECK(has(psp.view().message, noMatch) && !psp.view().waiting && psp.ok() == "Clear filters" && psp.view().detail == "On this PSP: 0 games");
}

TEST(with_a_filter_of_the_server_and_a_search) {
    Shelf psp;
    psp.put_on_stick({3, 4, 6, 33, 36});
    psp.begin().filter().set("On this PSP").set("Genre", "Puzzle").show();
    CHECK((psp.names() == Strings{"A003", "A006", "D033", "D036"}));
    psp.press(Key::Search).type("D0");
    CHECK((psp.names() == Strings{"D033", "D036"}) && psp.view().detail == "On this PSP, Puzzle: 2 games");
    psp.press(Key::Back);
    psp.filter().set("Genre", "Any").show();
    CHECK((psp.names() == Strings{"A003", "A004", "A006", "D033", "D036"}));
}

TEST(sorting_within_a_filter) {
    Shelf psp;
    for (int i = 0; i < 60; ++i) psp.site.games.at(static_cast<size_t>(i)).files.at(0).size = 1000 + static_cast<uint64_t>(i * 37 % 60);
    psp.serve();
    for (const int i : {5, 8, 20, 41}) psp.put("ms0:/ISO/" + Shelf::name_of(i) + ".iso", an_iso("", 40'000));
    psp.begin().filter().set("On this PSP").show();
    psp.sort_by("Largest first");
    // 5: 5, 8: 56, 20: 20, 41: 17
    CHECK((psp.names() == Strings{"A008", "C020", "E041", "A005"}) && psp.view().detail == "On this PSP: 4 games" && psp.view().letters.empty());
    CHECK(psp.files.files.at(data + "/sort.txt").data == "largest\n");
}

// The server is away in the middle. What the copy knows comes all the same, and the rest once it answers again.
TEST(a_page_that_fails_in_the_middle) {
    Shelf psp(200);
    psp.do_not_save();
    psp.put_on_stick({2, 30, 110, 190});
    psp.begin().filter().set("On this PSP");
    int pages = 0;
    psp.site.afterPage = [&] { pages += has(psp.site.asked.back().url, byIds); };
    psp.app->key(Key::Back);
    psp.work_until([&] { return pages == 2; });
    psp.site.nets[origin] = rb::Net::Offline;
    psp.settle();
    CHECK(psp.view().total == 2 && psp.view().detail == "On this PSP: 2 so far" && psp.view().bar == "Only 50 of 200 games are known");
    // It asks again by itself, but not all the time.
    const size_t asked = psp.site.asked.size();
    psp.pass(5);
    CHECK(psp.site.asked.size() == asked);
    psp.pass(30);
    CHECK(psp.site.asked.size() > asked && psp.site.asked.size() <= asked + 4 && psp.view().total == 2);
    psp.site.nets.clear();
    pages = 0;
    psp.pass(12);
    CHECK((psp.names() == Strings{"A002", "D030", "L110", "T190"}) && psp.view().detail == "On this PSP: 4 games" && psp.view().bar.empty());
    CHECK(pages <= 6 + 4);  // the 150 others, and what the screen shows
}

// What the page says is about the last answer, not about one before it.
TEST(it_goes_on_after_a_failure) {
    for (const bool found : {false, true}) {
        Shelf psp(200);
        psp.do_not_save();
        if (found) psp.put_on_stick({2});
        psp.begin().filter().set("On this PSP");
        int pages = 0;
        psp.site.afterPage = [&] { pages += has(psp.site.asked.back().url, byIds); };
        psp.app->key(Key::Back);
        psp.work_until([&] { return pages == 2; });
        psp.site.nets[origin] = rb::Net::Offline;
        psp.settle();
        CHECK(has(psp.view().message + psp.view().bar, found ? "Only 50 of 200" : "The server doesn't answer") && !psp.view().waiting);
        psp.site.nets.clear();
        psp.clock += 12;
        psp.app->tick();
        pages = 0;
        psp.work_until([&] { return pages == 3; });
        const View now = psp.view();
        CHECK((found ? now.bar : now.message).starts_with("Looked at 125 of 200") && !has(now.message + now.bar, "answer"));
        CHECK(found || (now.waiting && psp.ok().empty()));
        psp.settle();
        CHECK(psp.view().total == found && psp.view().bar.empty());
    }
}

TEST(the_network_comes_back) {
    Shelf psp(100);
    psp.do_not_save();
    psp.put_on_stick({80});
    psp.begin().filter().set("On this PSP");
    psp.site.nets[origin + "/api/roms?with_files=true"] = rb::Net::Offline;
    psp.show();
    CHECK(psp.view().total == 0 && has(psp.view().message, "No game found. The server doesn't answer, and 100 games aren't saved here."));
    CHECK(psp.ok() == "Try again" && label(psp.view(), Key::Select) == "Clear filters" && !psp.view().waiting);
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.names() == Strings{"I080"});
}

TEST(a_page_that_is_too_large_or_can_not_be_read) {
    Shelf psp;
    psp.do_not_save();
    psp.put_on_stick({2, 40});
    psp.site.mostGames = 7;
    psp.site.monsters = {psp.site.games.at(12).id};
    psp.begin().filter().set("On this PSP").show();
    CHECK((psp.names() == Strings{"A002", "E040"}) && psp.view().detail == "On this PSP: 2 games" && psp.view().bar.empty());
    psp.filter().set("On this PSP").show();
    CHECK(psp.view().total == 57);  // without the one that nobody can read
}

TEST(short_of_memory_in_the_middle) {
    Shelf psp(100);
    psp.do_not_save();
    psp.put_on_stick({2, 80});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return psp.view().total == 1; });
    psp.site.noMemoryFor = byIds;
    psp.settle();
    CHECK(psp.view().total == 1 && has(psp.view().bar, "Only "));
    const size_t asked = psp.site.asked.size();
    psp.pass(5);
    CHECK(psp.site.asked.size() == asked);
    psp.site.noMemoryFor.clear();
    psp.pass(12);
    CHECK((psp.names() == Strings{"A002", "I080"}));
}

// The server isn't to blame then.
TEST(short_of_memory_with_nothing_found) {
    Shelf psp(100);
    psp.do_not_save();
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return has(psp.view().message, "Looked at 25"); });
    psp.site.noMemoryFor = byIds;
    psp.settle();
    CHECK(has(psp.view().message, "ran out of memory") && !has(psp.view().message, "server") && psp.ok() == "Try again");
    psp.site.noMemoryFor.clear();
    psp.press(Key::Ok);
    CHECK(has(psp.view().message, noMatch));
}

// The same when the games that come next are saved here, so that the server isn't asked for them.
TEST(it_goes_on_with_saved_games) {
    Shelf psp(200);
    psp.begin().filter().set("On this PSP").show();
    CHECK(has(psp.view().message, noMatch));  // all are saved now
    psp.start();
    psp.open_library();
    const int asked = psp.site.count(byIds);
    psp.filter().set("On this PSP");
    bool fails = true;
    psp.files.before = [&](std::string_view name, const std::string&) {
        if (fails && name == "free_bytes" && has(psp.view().message, "Looked at 50")) throw std::bad_alloc();
    };
    psp.press(Key::Back);
    CHECK(has(psp.view().message, "ran out of memory"));
    fails = false;
    psp.clock += 12;
    psp.app->tick();
    psp.work_until([&] { return has(psp.view().message, "Looked at 100"); });
    CHECK(psp.view().waiting && psp.ok().empty());
    psp.settle();
    CHECK(has(psp.view().message, noMatch));
    CHECK(psp.site.count(byIds) < asked + 5);  // of 8 pages
}

// The look after a download comes at a bad moment.
TEST(short_of_memory_when_a_download_ends) {
    Shelf psp;
    psp.begin().filter().set("On this PSP").set("On this PSP").show();
    psp.to_game("A003").press({Key::Ok, Key::Ok}).press({Key::Back, Key::Back});
    CHECK(psp.view().total == 60);
    psp.app->work(Worker::Downloads);
    CHECK(psp.holds("ms0:/ISO/A003.iso"));
    psp.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    psp.pass(2);
    psp.files.before = nullptr;
    psp.pass(15);
    CHECK(psp.view().detail == "Not on this PSP: 59 games");
}

// The player leaves the console and opens it again while the PSP looks for the game that has just come.
TEST(opened_again_during_the_look_after_a_download) {
    for (int when = 1; when <= 6; ++when) {
        Shelf psp;
        psp.begin().filter().set("On this PSP").set("On this PSP").show();
        psp.to_game("A003").press({Key::Ok, Key::Ok}).press({Key::Back, Key::Back});
        psp.app->work(Worker::Downloads);
        int looks = 0;
        psp.files.before = [&](std::string_view name, const std::string&) {
            if (name != "free_bytes" || ++looks != when) return;
            psp.app->key(Key::Back);
            psp.app->key(Key::Ok);
            CHECK(psp.view().kind == Kind::Library);
        };
        psp.pass(15);
        CHECK(looks >= when && psp.view().detail == "Not on this PSP: 59 games");
    }
}

TEST(offline_with_the_saved_list) {
    Shelf psp(100);
    psp.put_on_stick({2, 40, 80});
    psp.begin();  // the first games are saved
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    psp.open_library();
    psp.filter();
    CHECK((psp.row_texts() == Strings{"Sort by", "On this PSP", "Fits in the free space", "Favourites", "Favourites in RomM", "Clear filters"}));
    psp.set("On this PSP").show();
    CHECK(psp.view().total >= 1 && psp.view().cells.at(0).name == "A002" && has(psp.view().detail, " so far"));
    CHECK(has(psp.view().bar, " of 100 games are known") && psp.view().message.empty());
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK((psp.names() == Strings{"A002", "E040", "I080"}) && psp.view().detail == "On this PSP: 3 games");
}

// ---- What changes while it is on

TEST(a_download_that_ends) {
    Shelf psp;
    psp.put_on_stick({0});
    psp.begin().filter().set("On this PSP").set("On this PSP").show();
    CHECK(psp.view().total == 59 && psp.view().cells.at(0).name == "A001");
    psp.to_game("A003").press({Key::Ok, Key::Ok});
    const int asked = psp.site.count(byIds), others = psp.site.count(orders);
    psp.download();
    CHECK(psp.holds("ms0:/ISO/A003.iso"));
    psp.press({Key::Back, Key::Back});
    CHECK(psp.view().kind == Kind::Library && psp.view().total == 58 && psp.view().detail == "Not on this PSP: 58 games");
    CHECK(psp.site.count(byIds) <= asked + 1 && psp.site.count(orders) == others);  // no new walk
    psp.filter().set("On this PSP").set("On this PSP").show();
    CHECK((psp.names() == Strings{"A000", "A003"}));
}

// The page changes under the cursor, so the next key only shows that.
TEST(a_key_never_hits_the_game_that_took_the_place) {
    Shelf psp;
    psp.begin().filter().set("On this PSP").set("On this PSP").show();
    psp.press(Key::Select);  // A000
    psp.press({Key::Downloads, Key::Ok, Key::Back, Key::Back});
    if (psp.view().kind != Kind::Library) psp.press(Key::Back);
    psp.app->work(Worker::Downloads);
    ++psp.clock;
    psp.app->tick();
    psp.app->view();
    while (psp.app->work(Worker::Jobs)) {}
    psp.app->key(Key::Ok);
    CHECK(psp.view().kind == Kind::Library && psp.view().cells.at(0).name == "A001");
    psp.app->key(Key::Ok);
    CHECK(psp.view().kind == Kind::Game && psp.view().title == "A001");
}

TEST(a_game_that_is_deleted) {
    Shelf psp;
    psp.add("Large", 300'000);
    for (const int i : {4, 9}) psp.put("ms0:/ISO/" + Shelf::name_of(i) + ".iso", an_iso("", 400'000));
    psp.files.space = rb::spareBytes + 100'000;
    psp.begin().filter().set("On this PSP").show();
    CHECK((psp.names() == Strings{"A004", "A009"}));
    psp.press(Key::Search).type("Large");
    psp.filter().set("Clear filters").show();
    psp.press({Key::Ok, Key::Ok});
    CHECK(psp.view().kind == Kind::Room);
    psp.go_to("A004").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    psp.download().pass(3);
    CHECK(!psp.holds("ms0:/ISO/A004.iso") && psp.holds("ms0:/ISO/Large.iso"));
    while (psp.view().kind != Kind::Library) psp.press(Key::Back);
    psp.press(Key::Back);
    const int asked = psp.site.count(byIds);
    psp.filter().set("On this PSP").show();
    CHECK((psp.names() == Strings{"A009", "Large"}));
    CHECK(psp.site.count(byIds) <= asked + 1);
}

TEST(what_fits_in_the_free_space) {
    Shelf psp;
    for (int i = 0; i < 60; ++i) psp.site.games.at(static_cast<size_t>(i)).files.at(0).size = static_cast<uint64_t>(i + 1) * MB;
    psp.begin();
    psp.files.space = rb::spareBytes + 10 * MB + MB / 2;
    psp.filter().set("Fits in the free space").show();
    CHECK(psp.view().detail == "Fits: 10 games");
    CHECK(psp.names() == some(10, [](int) { return true; }));
    // Files take and give space.
    psp.files.space = rb::spareBytes + 20 * MB + MB / 2;
    psp.pass(12);
    CHECK(psp.view().detail == "Fits: 20 games");
    psp.files.space = rb::spareBytes - 1;
    psp.pass(12);
    CHECK(psp.view().total == 0 && has(psp.view().message, noMatch));
    psp.files.space = rb::spareBytes + 8 * MB + MB / 2;
    psp.pass(12);
    CHECK(psp.view().detail == "Fits: 8 games");
    // What the queue still needs isn't free.
    psp.to_game("A004").press({Key::Ok, Key::Ok});
    CHECK(psp.view().title == "Downloads" && psp.view().total == 1);
    psp.press({Key::Back, Key::Back});
    if (psp.view().kind != Kind::Library) psp.press(Key::Back);
    // It doesn't count against the game itself.
    CHECK((psp.names() == Strings{"A000", "A001", "A002", "A004"}));
}

TEST(fits_together_with_not_here) {
    Shelf psp;
    psp.put_on_stick({0, 1});
    psp.begin().filter().set("Fits in the free space").set("On this PSP").set("On this PSP").set("Genre", "Puzzle").show();
    CHECK(psp.view().detail == "Not on this PSP, Fits, Puzzle: 19 games" && psp.names().at(0) == "A003");
}

TEST(other_folders) {
    Shelf psp;
    psp.add("Kid", 1000, "snes", ".sfc");
    psp.put("ms0:/ROMs/snes/Kid.sfc", "old");
    psp.site.platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
    psp.start();
    psp.open_library("Super Nintendo");
    psp.filter().set("On this PSP").show();
    CHECK(psp.names() == Strings{"Kid"});
    psp.put("ms0:/ROMs/other/Other.sfc", "old");
    psp.press(Key::Downloads);
    psp.to_tab("Settings").go_to("Folders").press(Key::Ok).go_to("Super Nintendo").press(Key::Ok).go_to("other").press(Key::Ok);
    for (int i = 0; i < 9 && psp.view().kind != Kind::Library; ++i) psp.press(Key::Back);
    CHECK(psp.names() == Strings{"Other"});
}

// ---- Answers that come too late

TEST(an_old_answer_is_dropped) {
    // While the server answers, the player clears the filter.
    for (const std::string& part : {orders, byIds}) {
        Shelf psp;
        psp.put_on_stick({3});
        psp.do_not_save();
        psp.begin().filter().set("On this PSP").set("Genre", "Puzzle");
        bool changed = false;
        psp.site.afterPage = [&] {
            if (changed || !has(psp.site.asked.back().url, part) || !has(part == orders ? psp.site.asked.back().url : "genres", "genres")) return;
            changed = true;
            for (const Key key : {Key::Sort, Key::Up}) psp.app->key(key);
            for (int i = 0; i < 9; ++i) psp.app->key(Key::Down);
            for (const Key key : {Key::Ok, Key::Back}) psp.app->key(key);
        };
        psp.show();
        CHECK(changed && psp.view().total == 60 && psp.view().detail == "60 games" && psp.view().bar.empty());
    }
}

TEST(another_filter_in_the_middle) {
    Shelf psp(330);
    psp.put_on_stick({2, 200});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return psp.view().total == 1; });
    for (const Key key : {Key::Sort, Key::Down, Key::Ok, Key::Back}) psp.app->key(key);
    psp.settle();
    CHECK(psp.view().detail == "Not on this PSP: 328 games" && psp.view().cells.at(2).name == "A003");
}

// ---- The stick

TEST(the_stick_is_read_once) {
    for (const bool fails : {false, true}) {
        Shelf psp(330);
        psp.put_on_stick({2, 200});
        psp.begin();
        int scans = 0;
        psp.files.before = [&](std::string_view name, const std::string& path) {
            if (name != "list" || path != "ms0:/ISO") return;
            ++scans;
            if (fails) psp.files.failAt = psp.files.calls + 1;
        };
        psp.filter().set("On this PSP").show();
        if (!fails) CHECK(scans == 0 && psp.view().total == 2);
        // One that can't be read isn't read again for each of the 14 pages.
        if (fails) CHECK(scans <= 3);
    }
}

TEST(before_the_battery_ends) {
    Shelf psp(330);
    psp.put_on_stick({2, 200});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return psp.view().total == 1; });
    psp.app->hold("The battery is low.");
    const size_t asked = psp.site.asked.size();
    psp.settle();
    CHECK(psp.app->holding() && psp.site.asked.size() <= asked + 1 && psp.view().total == 1);
    psp.app->hold("");
    psp.settle();
    CHECK(psp.view().total == 2);
}

TEST_MAIN
