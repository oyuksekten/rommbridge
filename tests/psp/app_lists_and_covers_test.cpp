// The game lists and the covers are saved and loaded apart from each other: the page about them, in the whole app.
#include "app_tools_psp.hpp"

#include "../../core/source/app_text.hpp"

namespace {

const std::string orders = "with_rom_id_index=true", pictures = "/cover/small";
const std::string png("\x89PNG\r\n\x1a\n", 8);

// 60 games for the PSP and one for the Super Nintendo, each with a cover.
struct Shelves : Psp {
    Shelves() {
        packCover = [](const std::string& file, bool&) { return "packed " + file; };
        site.coverTime = "1";
        site.games.clear();
        for (int i = 0; i < 60; ++i) add("Game " + std::to_string(1000 + i), 1000);
        add("Other", 1000, "snes", ".sfc");
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":60},
            {"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
        site.icon = [](const std::string& url) { return rb::Reply{200, an_ico(png + url)}; };
    }
    Shelves& restart() {
        start();
        return *this;
    }
    Shelves& open() {
        if (view().kind == Kind::Room) press(Key::Back);
        at(gameLists);
        CHECK(view().title == "Lists and covers" && view().rows.size() == 3);
        return *this;
    }
    // Up to its question.
    Shelves& choose(const SavedRow& what) {
        if (view().kind == Kind::Room) press(Key::Back);
        at(what).press(Key::Ok);
        if (view().kind == Kind::Room) press(Key::Downloads);
        return *this;
    }
    // Says yes, and nothing is done yet.
    void agree() {
        CHECK(view().asks);
        app->key(Key::Right);
        app->key(Key::Ok);
        while (app->work(Worker::Jobs)) {}  // only the count
    }
    // The workers go on until so many requests, or a few more, have this in their address.
    void until(const std::string& part, int count) {
        for (int i = 0; i < 2000 && site.count(part) < count; ++i) app->work(Worker::Jobs) || app->work(Worker::Covers);
        CHECK(site.count(part) >= count);
        ++clock;
        app->tick();
    }
    std::string the(const SavedRow& of) const { return saved_row(of).detail; }
    std::map<std::string, std::string> saved(const std::string& folder) const {
        std::map<std::string, std::string> all;
        for (const auto& [path, file] : files.files)
            if (path.starts_with(data + folder)) all[path] = file.data;
        return all;
    }
    std::map<std::string, std::string> lists() const { return saved("/lists/"); }
    std::map<std::string, std::string> covers() const { return saved("/covers/"); }
    std::string choice(const std::string& name) {
        const auto file = files.files.find(data + "/" + name);
        return file == files.files.end() ? "" : file->second.data;
    }
    // Two consoles are saved, the switch for the lists is off, and the server has a third one now.
    Shelves& with_a_new_console() {
        restart().choose(allLists).agree();
        settle();
        files.write_atomic(data + "/save-lists.txt", "don't save\n");
        site.platforms.insert(site.platforms.size() - 1, R"(,{"id":5,"slug":"psx","name":"PlayStation","rom_count":1})");
        add("Old", 1000, "psx", ".bin");
        return restart();
    }
    size_t consoles_without_the_server() {
        site.nets[origin] = rb::Net::Offline;
        return restart().view().tiles.size() - 1;  // the first is My games
    }
    // The covers of all games are there.
    bool has_covers() {
        const int asked = site.count(pictures);
        choose(allCovers);
        const bool all = !view().asks && has(view().message, "All covers of these consoles are saved already.");
        press(Key::Back);
        return all && site.count(pictures) == asked;
    }
    // So are all games, in all orders.
    bool has_lists() {
        const auto files = lists();
        return std::ranges::count_if(files, [](const auto& file) { return file.first.ends_with(".order"); }) == 12 && holds_all(files);
    }

private:
    static bool holds_all(const std::map<std::string, std::string>& files) {
        std::string all;
        for (const auto& [path, content] : files) all += content;
        for (int i = 0; i < 60; ++i)
            if (!has(all, "Game " + std::to_string(1000 + i))) return false;
        return has(all, "Other.sfc");
    }
};

}  // namespace

// ---- The three pages

TEST(back_to_the_row_that_opened_the_page) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        psp.restart().at(lists ? gameLists : gameCovers).press(Key::Ok);
        CHECK(psp.view().title == (lists ? "Game lists" : "Covers") && psp.view().detail == "Lists and covers" && psp.view().cursor == 0);
        psp.press({Key::Down, Key::Down, Key::Back});
        CHECK(psp.view().title == "Lists and covers" && psp.view().detail == "Settings" && psp.view().cursor == (lists ? 0 : 1));
        psp.press(Key::Back);
        CHECK(psp.view().title == "Settings" && psp.row_at_cursor() == "Lists and covers");
    }
}

// All three follow what loads, and the first page also after that of a part was open.
TEST(the_first_page_follows) {
    Shelves psp;
    psp.restart().open();
    CHECK(psp.the(gameCovers) == "None saved" && psp.the(gameLists).ends_with(" saved"));
    psp.choose(allLists).agree();
    CHECK(psp.view().title == "Game lists" && psp.view().rows[0].percent == 0 && psp.the(allLists) == "0 of 61 games, 0%");
    psp.app->key(Key::Back);
    CHECK(psp.the(gameLists) == "0 of 61 games, 0%" && psp.view().rows[0].percent == 0 && psp.the(gameCovers) == "None saved");
    psp.settle();
    CHECK(psp.the(gameLists) == psp.the(deleteLists) + " saved" && psp.view().rows[0].percent == -1);
}

// The files are deleted when the player is on another page. That of the other part says nothing, and the first one tells it then.
TEST(a_late_answer_is_only_told_where_it_belongs) {
    for (const bool lists : {true, false})
        for (const bool fails : {true, false})
            for (const bool other : {true, false}) {
                Shelves psp;
                psp.restart().choose(byBoth).agree();
                psp.settle();
                psp.keys_to(lists ? deleteLists : deleteCovers);
                for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key);
                psp.keys_to(other ? (lists ? allCovers : allLists) : byBoth);
                const std::string rest = psp.view().message;
                psp.files.before = [&](std::string_view call, const std::string& path) {
                    if (fails && call == "remove" && has(path, lists ? "/lists/" : "/covers/")) psp.files.failAt = psp.files.calls + 1;
                };
                psp.settle();
                CHECK((lists ? psp.lists() : psp.covers()).empty() == !fails);
                if (other) {
                    CHECK(psp.view().message == rest);
                    psp.app->key(Key::Back);
                }
                const std::string told = lists ? fails ? "Some game lists couldn't be deleted." : "The saved game lists are deleted."
                                               : fails ? "Some covers couldn't be deleted." : "The saved covers are deleted.";
                CHECK(psp.view().title == "Lists and covers" && psp.view().message == told);
            }
}

// What the player does next on the page of the lists is news too: the first page doesn't go on telling of the covers.
TEST(what_was_told_is_gone_after_the_next_choice_on_any_page) {
    Shelves psp;
    psp.restart().choose(allCovers).agree();
    psp.settle();
    psp.keys_to(deleteCovers);
    for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key);
    psp.keys_to(allLists);
    psp.settle();  // the covers are deleted now, and the first page has that
    psp.press({Key::Ok, Key::Downloads});
    psp.agree();
    CHECK(psp.view().title == "Game lists");
    psp.app->key(Key::Back);
    CHECK(psp.view().title == "Lists and covers" && !has(psp.view().message, "are deleted") && has(psp.view().message, "left"));
    psp.app->hold("The battery is low.");
    CHECK(psp.view().message == "The battery is low.");
}

// The stick was away when the first page opened.
TEST(a_size_that_was_not_known_is_counted_on_the_page_of_the_part) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        psp.restart().choose(byBoth).agree();
        psp.settle();
        psp.restart();
        bool away = true;
        psp.files.before = [&](std::string_view, const std::string& path) {
            if (away && has(path, lists ? "/lists" : "/covers")) psp.files.failAt = psp.files.calls + 1;
        };
        psp.open();
        const SavedRow first = lists ? gameLists : gameCovers, size = lists ? deleteLists : deleteCovers;
        CHECK(psp.the(first).empty());
        away = false;
        psp.at(size).settle();
        CHECK(has(psp.the(size), "KB") && psp.the(first) == psp.the(size) + " saved");
    }
}

// ---- The switches

TEST(each_switch_alone) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        psp.restart().open();
        CHECK(psp.the(saveLists) == "On" && psp.the(saveCovers) == "On");  // nobody has chosen yet
        psp.at(lists ? saveCovers : saveLists).press(Key::Ok);
        CHECK(psp.the(saveLists) == (lists ? "On" : "Off") && psp.the(saveCovers) == (lists ? "Off" : "On"));
        const size_t before = psp.lists().size();  // from Home
        psp.restart().open_library();
        CHECK((psp.lists().size() > before) == lists && psp.covers().empty() == lists);
        CHECK(psp.choice("save-lists.txt") == (lists ? "" : "don't save\n") && psp.choice("save-covers.txt") == (lists ? "don't save\n" : ""));
        // It still shows what is there.
        psp.at(lists ? saveLists : saveCovers).press(Key::Ok);
        const int asked = psp.site.count(pictures);
        psp.restart().open_library();
        CHECK(psp.site.count(pictures) == asked + (lists ? 6 : 0));
        psp.site.nets[origin] = rb::Net::Offline;
        psp.restart();
        CHECK(psp.view().tiles.size() > 1);
    }
}

// The choice for the covers was made before there were lists.
TEST(the_choice_from_before_stays_for_the_covers) {
    Shelves psp;
    psp.files.write_atomic(data + "/save-covers.txt", "don't save\n");
    psp.files.write_atomic(data + "/all-covers.txt", "no\n");
    psp.restart().open_library();
    psp.open();
    CHECK(psp.the(saveLists) == "On" && psp.the(saveCovers) == "Off" && psp.covers().empty() && !psp.lists().empty());
    CHECK(psp.choice("save-covers.txt") == "don't save\n" && psp.choice("all-covers.txt") == "no\n");
}

// Off is only about what comes while the player browses.
TEST(all_of_them_come_with_the_switch_off) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        const SavedRow all = lists ? allLists : allCovers, save = lists ? saveLists : saveCovers;
        psp.restart().at(save).press(Key::Ok);
        psp.choose(all);
        CHECK(psp.view().title == (lists ? "Download all game lists?" : "Download all covers?") && !has(psp.view().message, " off"));
        psp.agree();
        CHECK(psp.the(all).ends_with("%"));
        psp.settle();
        CHECK(psp.the(all) == "Done" && psp.the(save) == "Off" && (lists ? psp.has_lists() : psp.has_covers()));
        CHECK(psp.choice(lists ? "save-lists.txt" : "save-covers.txt") == "don't save\n");
    }
}

TEST(switching_off_stops_no_download) {
    Shelves psp;
    psp.restart().choose(byBoth).agree();
    psp.until(orders, 2);
    for (const SavedRow& row : {saveLists, saveCovers}) {
        psp.keys_to(row);
        psp.app->key(Key::Ok);
    }
    CHECK(psp.the(saveLists) == "Off" && psp.the(saveCovers) == "Off");
    CHECK(psp.the(allLists).ends_with("%") && psp.the(allCovers) == "Comes next");
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.the(allCovers) == "Done" && psp.has_lists() && psp.has_covers());
}

// Off before it was started, or while it loads. The files are as the app has always written them.
TEST(a_restart_with_the_switches_off) {
    for (const bool before : {true, false}) {
        for (const bool inLists : {true, false}) {
            Shelves psp;
            const auto off = [&] {
                for (const char* name : {"/save-lists.txt", "/save-covers.txt"}) psp.files.write_atomic(data + name, "don't save\n");
            };
            if (before) off();
            psp.restart().choose(byBoth).agree();
            psp.until(inLists ? orders : pictures, 3);
            while (psp.app->work(Worker::Jobs)) {}
            if (!before) off();
            CHECK(psp.choice("all-lists.txt") == (inLists ? "yes\n" : "no\n") && psp.choice("all-covers.txt") == "yes\n");
            const int pages = psp.site.count(orders);
            psp.restart();
            CHECK(psp.choice("all-lists.txt") == "no\n" && psp.choice("all-covers.txt") == "no\n");
            CHECK(psp.has_lists() && psp.has_covers() && (inLists || psp.site.count(orders) == pages));
            psp.open();
            CHECK(psp.the(saveLists) == "Off" && psp.the(saveCovers) == "Off");
        }
    }
}

// What the player looks at isn't saved, also while all of the others load.
TEST(browsing_with_the_switches_off_saves_nothing_new) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        for (const char* name : {"/save-lists.txt", "/save-covers.txt"}) psp.files.write_atomic(data + name, "don't save\n");
        psp.restart().open_library();
        CHECK(psp.lists().empty() && psp.covers().empty());
        psp.choose(lists ? allLists : allCovers).agree();
        psp.until(lists ? orders : pictures, 2);
        for (int i = 0; i < 3; ++i) psp.app->key(Key::Back);
        psp.settle().pass(3);
        psp.restart().open_library();
        CHECK((lists ? psp.covers() : psp.lists()).empty() && !(lists ? psp.lists() : psp.covers()).empty());
    }
}

// The player sees the server's newest state. The copy gets it when all are downloaded again, or when the switch is on again.
TEST(saved_lists_follow_the_server_with_the_switch_off) {
    Shelves psp;
    psp.files.write_atomic(data + "/save-lists.txt", "don't save\n");
    psp.restart().choose(allLists).agree();
    psp.settle();
    const auto before = psp.lists();
    for (Game& game : psp.site.games)
        if (game.name == "Game 1000") game.name = "Game 1000b", game.changed = "2027-01-01T00:00:00+00:00";
    const auto name = [&] { return psp.view().cells.at(0).name; };
    psp.restart().open_library();
    CHECK(name() == "Game 1000b" && psp.lists() == before);
    psp.choose(allLists).agree();
    psp.settle();
    psp.site.nets[origin] = rb::Net::Offline;
    psp.restart().open_library();
    CHECK(name() == "Game 1000b");
}

// Home saves the consoles only with the switch on.
TEST(all_lists_bring_a_new_console_with_the_switch_off) {
    Shelves psp;
    psp.with_a_new_console().choose(allLists).agree();
    psp.settle();
    CHECK(psp.consoles_without_the_server() == 3);
    for (const rb::Tile& tile : psp.view().tiles) CHECK(tile.symbol != rb::RowIcon::None || psp.app->icon(tile.icon).starts_with(png));
    psp.open_platform("PlayStation");
    CHECK(psp.view().cells.size() == 1);
}

// Only the request for the consoles fails, and then it is answered. Until then the saved ones stay.
TEST(the_consoles_do_not_come_at_first) {
    Shelves psp;
    psp.with_a_new_console().choose(allLists).agree();
    const auto before = psp.lists();
    psp.site.nets[origin + "/api/platforms"] = rb::Net::Offline;
    const int asked = psp.site.count("/api/platforms");
    psp.pass(2);
    CHECK(psp.view().message == "The server doesn't answer. It tries again soon." && psp.lists() == before && psp.site.count(orders) == 12);
    psp.pass(400);
    CHECK(psp.the(allLists).starts_with("Stopped, ") && psp.view().warns && psp.lists() == before && psp.site.count("/api/platforms") == asked + 3);
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.consoles_without_the_server() == 3);
}

TEST(stopped_while_it_asks_for_the_consoles) {
    Shelves psp;
    psp.with_a_new_console().choose(allLists).agree();
    const auto before = psp.lists();
    psp.site.hold = true;
    std::thread worker([&] { psp.app->work(Worker::Covers); });
    {
        std::unique_lock lock(psp.site.mutex);
        CHECK(psp.site.changed.wait_for(lock, std::chrono::seconds(20), [&] { return psp.site.held == 1; }));
        CHECK(psp.site.asked.back().url.ends_with("/api/platforms"));
    }
    CHECK(psp.view().keys.front().second == "Stop");
    psp.app->key(Key::Ok);
    {
        const std::lock_guard lock(psp.site.mutex);
        psp.site.hold = false;
        psp.site.changed.notify_all();
    }
    worker.join();
    psp.settle();
    CHECK(psp.the(allLists).empty() && psp.choice("all-lists.txt") == "no\n" && psp.lists() == before);
    // The next one asks again.
    psp.choose(allLists).agree();
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.consoles_without_the_server() == 3);
}

TEST(no_room_with_the_switches_off) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        for (const char* name : {"/save-lists.txt", "/save-covers.txt"}) psp.files.write_atomic(data + name, "don't save\n");
        psp.files.space = rb::spareBytes;
        psp.restart().choose(lists ? allLists : allCovers).agree();
        psp.settle();
        CHECK(psp.the(lists ? allLists : allCovers).starts_with("Stopped, ") && psp.view().warns);
        CHECK(has(psp.view().message, lists ? "No more game lists are saved: 64 MB" : "No more covers are saved: 64 MB"));
    }
}

// ---- One of them

TEST(all_lists_and_no_cover) {
    Shelves psp;
    psp.restart().choose(allLists);
    CHECK(psp.view().title == "Download all game lists?" && !has(psp.view().message, "cover"));
    psp.agree();
    CHECK(psp.the(allLists) == "0 of 61 games, 0%" && psp.the(allCovers).empty());
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.has_lists() && psp.covers().empty() && psp.site.count(pictures) == 0);
}

TEST(all_covers_and_no_list) {
    for (const bool off : {false, true}) {
        Shelves psp;
        psp.restart().open();
        if (off) psp.at(saveLists).press(Key::Ok);
        const auto lists = psp.lists();
        psp.choose(allCovers);
        CHECK(psp.view().title == "Download all covers?" && !has(psp.view().message, "list") && has(psp.view().message, "About 61 covers are missing."));
        psp.agree();
        psp.settle();
        CHECK(psp.the(allCovers) == "Done" && psp.the(allLists).empty() && psp.lists() == lists && psp.site.count(orders) == 0);
        CHECK(psp.has_covers());
    }
}

// They wait for the network, and games that the player has put on the stick are found meanwhile.
TEST(own_games_are_found_while_all_covers_wait) {
    Shelves psp;
    psp.restart().choose(allCovers).agree();
    psp.until(pictures, 5);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc"));
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(2);
    CHECK(psp.the(allCovers) != "Done" && !psp.the(allCovers).starts_with("Stopped") && !psp.the(allCovers).empty());
    for (int i = 0; i < 3 && psp.view().title != "Settings"; ++i) psp.press(Key::Back);
    for (int i = 0; i < 4 && psp.view().kind != Kind::Home; ++i) psp.press(Key::NextTab);
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.at(0).detail == "1 game");
}

// The same while all lists wait. A console whose list isn't there yet is looked through later, once it is.
TEST(the_look_through_the_lists_waits_for_all_lists) {
    Shelves psp;
    psp.restart().at(saveLists).press(Key::Ok);
    psp.at(deleteLists).press(Key::Ok);
    if (psp.view().asks) psp.press({Key::Right, Key::Ok});
    psp.at(saveLists).press(Key::Ok);
    CHECK(psp.lists().empty());
    psp.choose(allLists).agree();
    psp.until(orders, psp.site.count(orders) + 1);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.put("ms0:/ROMs/snes/Other.sfc", "rom");
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc"));
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(2);
    CHECK(psp.the(allLists) != "Done" && !psp.the(allLists).starts_with("Stopped") && !psp.the(allLists).empty());
    const auto home = [&] {
        for (int i = 0; i < 3 && psp.view().title != "Settings"; ++i) psp.press(Key::Back);
        for (int i = 0; i < 4 && psp.view().kind != Kind::Home; ++i) psp.press(Key::NextTab);
        CHECK(psp.view().kind == Kind::Home);
    };
    home();
    CHECK(psp.view().tiles.at(0).detail == "2 games");

    psp.site.nets.clear();
    psp.app->network_back();
    psp.pass(60);
    psp.at(allLists);
    CHECK(psp.the(allLists) == "Done" && psp.has_lists());
    home();
    psp.pass(2).open_platform("My games");
    CHECK(psp.view().detail == "2 games");
    psp.to_game("Other").press(Key::Ok);
    CHECK(std::ranges::contains(psp.row_texts(), "Delete"));
}

// They were looked through before there was a list, and found nothing.
TEST(all_lists_find_the_games_that_are_here) {
    Shelves psp;
    psp.restart().at(saveLists).press(Key::Ok);
    psp.at(deleteLists).press(Key::Ok);
    if (psp.view().asks) psp.press({Key::Right, Key::Ok});
    psp.at(saveLists).press(Key::Ok);
    psp.put("ms0:/ROMs/snes/Other.sfc", "rom");
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(30);
    CHECK(psp.lists().empty());
    psp.choose(allLists).agree();
    psp.pass(60);
    psp.at(allLists);
    CHECK(psp.the(allLists) == "Done" && psp.has_lists());
    for (int i = 0; i < 3 && psp.view().title != "Settings"; ++i) psp.press(Key::Back);
    for (int i = 0; i < 4 && psp.view().kind != Kind::Home; ++i) psp.press(Key::NextTab);
    psp.pass(2).open_platform("My games");
    psp.to_game("Other").press(Key::Ok);
    CHECK(std::ranges::contains(psp.row_texts(), "Delete"));
}

// The lists say nothing about it, and their copy doesn't either.
TEST(all_covers_finds_a_game_that_no_list_has) {
    Shelves psp;
    psp.restart().choose(allLists).agree();
    psp.settle();
    psp.add("Game 2000", 1000);
    psp.choose(allCovers).agree();
    psp.settle();
    CHECK(psp.site.count(pictures) == 62);
}

TEST(all_lists_brings_the_consoles_and_their_icons) {
    Shelves psp;
    psp.restart().at(saveLists).press(Key::Ok);
    psp.at(deleteLists).press(Key::Ok);
    if (psp.view().asks) psp.press({Key::Right, Key::Ok});
    CHECK(psp.lists().empty() && psp.the(deleteLists) == "None");
    psp.at(saveLists).press(Key::Ok);
    psp.choose(allLists).agree();
    psp.settle();
    psp.site.nets[origin] = rb::Net::Offline;
    psp.restart();
    CHECK(psp.view().tiles.size() == 3);
    for (const rb::Tile& tile : psp.view().tiles) CHECK(tile.symbol != rb::RowIcon::None || psp.app->icon(tile.icon).starts_with(png));
}

// ---- Both

TEST(the_other_one_waits) {
    for (const bool listsFirst : {true, false}) {
        Shelves psp;
        const SavedRow first = listsFirst ? allLists : allCovers, second = listsFirst ? allCovers : allLists;
        psp.restart().choose(first).agree();
        psp.until(listsFirst ? orders : pictures, 2);
        // Without letting the first one go on: only the question's own steps.
        psp.keys_to(second);
        psp.app->key(Key::Ok);
        psp.app->key(Key::Downloads);
        while (!psp.view().asks && psp.app->work(Worker::Jobs)) {}
        psp.agree();
        CHECK(psp.the(second) == "Comes next" && psp.view().message == (listsFirst ? "The covers come after the game lists. You can leave this page." : "The game lists come after the covers. You can leave this page."));
        CHECK(psp.the(first).ends_with("%"));
        const int others = psp.site.count(listsFirst ? pictures : orders);
        for (int i = 0; i < 3000 && psp.the(second) == "Comes next"; ++i) {
            CHECK(psp.site.count(listsFirst ? pictures : orders) == others);
            psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers);
            psp.app->tick();
        }
        CHECK(psp.the(first) == "Done");
        psp.settle();
        CHECK(psp.the(second) == "Done" && psp.has_lists() && psp.has_covers());
    }
}

TEST(download_both_brings_the_lists_and_then_the_covers) {
    Shelves psp;
    psp.restart().open();
    CHECK(psp.view().rows[2].text == byBoth.text);
    psp.choose(byBoth);
    CHECK(psp.view().title == "Download all lists and covers?");
    CHECK(has(psp.view().message, "About 61 games aren't in the saved lists, and about 61 covers are missing. Together they take "));
    psp.press(Key::Ok);
    CHECK(psp.site.count(orders) == 0 && psp.choice("all-lists.txt") != "yes\n");  // not now
    psp.choose(byBoth).agree();
    CHECK(psp.the(allLists) == "0 of 61 games, 0%" && psp.the(allCovers) == "Comes next" && psp.the(byBoth).empty());
    psp.until(orders, 12);
    CHECK(psp.site.count(pictures) == 0);
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.the(allCovers) == "Done" && psp.has_lists() && psp.has_covers());
    CHECK(psp.choice("all-lists.txt") == "no\n" && psp.choice("all-covers.txt") == "no\n");
}

TEST(a_restart_in_each_half) {
    for (const bool inLists : {true, false}) {
        Shelves psp;
        psp.restart().choose(byBoth).agree();
        psp.until(inLists ? orders : pictures, 3);
        while (psp.app->work(Worker::Jobs)) {}  // the choices are written
        CHECK(psp.choice("all-lists.txt") == (inLists ? "yes\n" : "no\n") && psp.choice("all-covers.txt") == "yes\n");
        const int asked = psp.site.count(pictures);
        psp.restart();
        CHECK(psp.choice("all-lists.txt") == "no\n" && psp.choice("all-covers.txt") == "no\n");
        CHECK(psp.site.count(pictures) <= 61 + (inLists ? 0 : 1) && asked == (inLists ? 0 : 3));
        CHECK(psp.has_lists() && psp.has_covers());
    }
}

TEST(a_restart_in_each_one_alone) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        psp.restart().choose(lists ? allLists : allCovers).agree();
        psp.until(lists ? orders : pictures, 3);
        while (psp.app->work(Worker::Jobs)) {}
        CHECK((psp.choice("all-lists.txt") == "yes\n") == lists && (psp.choice("all-covers.txt") == "yes\n") == !lists);
        psp.restart();
        CHECK(lists ? psp.has_lists() && psp.site.count(pictures) == 0 : psp.has_covers() && psp.site.count(orders) == 0);
    }
}

TEST(download_both_means_both_also_when_they_are_off) {
    for (const int off : {1, 2, 3}) {
        Shelves psp;
        if (off & 1) psp.files.write_atomic(data + "/save-lists.txt", "don't save\n");
        if (off & 2) psp.files.write_atomic(data + "/save-covers.txt", "don't save\n");
        psp.restart().choose(byBoth);
        CHECK(psp.view().title == "Download all lists and covers?" && has(psp.view().message, "Together they take ") && !has(psp.view().message, " off"));
        psp.agree();
        CHECK(psp.the(allLists) == "0 of 61 games, 0%" && psp.the(allCovers) == "Comes next" && psp.view().keys.front().second == "Stop");
        psp.settle();
        CHECK(psp.the(allLists) == "Done" && psp.the(allCovers) == "Done" && psp.has_lists() && psp.has_covers());
    }
}

TEST(only_the_lists_fit) {
    Shelves psp;
    psp.files.space = rb::spareBytes + 100'000;
    psp.restart().choose(byBoth);
    CHECK(has(psp.view().message, "Only the lists fit: 64 MB always stay free."));
    psp.agree();
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.the(allCovers).empty() && psp.site.count(pictures) == 0 && psp.choice("all-covers.txt") != "yes\n");
}

TEST(stopping_one_or_both) {
    for (const int what : {0, 1, 2}) {
        Shelves psp;
        psp.restart().choose(byBoth).agree();
        psp.until(orders, 3);
        const auto press = [&](std::initializer_list<Key> keys) {
            for (const Key key : keys) psp.app->key(key);
            while (psp.app->work(Worker::Jobs)) {}
        };
        CHECK(psp.row_at_cursor() == byBoth.text && psp.view().keys.front().second == "Stop");
        if (what < 2) {
            psp.keys_to(what == 0 ? allLists : allCovers);
            press({Key::Ok});
        }
        if (what == 2) {
            press({Key::Ok});
            CHECK(psp.view().title == "Stop both downloads?");
            press({Key::Right, Key::Ok});
        }
        if (what != 1) CHECK(psp.the(allLists).empty() && psp.choice("all-lists.txt") == "no\n");
        if (what != 0) CHECK(psp.the(allCovers).empty() && psp.choice("all-covers.txt") == "no\n");
        psp.settle();
        CHECK(psp.the(allLists) == (what == 1 ? "Done" : "") && psp.the(allCovers) == (what == 0 ? "Done" : ""));
        CHECK((psp.site.count(pictures) > 0) == (what == 0));
    }
}

// ---- Deleting

TEST(deleting_one_leaves_the_other) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        psp.restart().choose(byBoth).agree();
        psp.settle();
        const auto others = lists ? psp.covers() : psp.lists();
        uint64_t size = 0;
        for (const auto& [path, content] : lists ? psp.lists() : psp.covers()) size += content.size();
        const SavedRow row = lists ? deleteLists : deleteCovers, other = lists ? deleteCovers : deleteLists;
        const std::string otherSize = psp.the(other);
        CHECK(psp.the(row) == rb::size_text(size));
        psp.at(row).press(Key::Ok);
        CHECK(psp.view().asks && has(psp.view().message, rb::size_text(size)));
        psp.press({Key::Right, Key::Ok});
        CHECK(psp.the(row) == "None" && psp.the(other) == otherSize && (lists ? psp.lists() : psp.covers()).empty());
        CHECK((lists ? psp.covers() : psp.lists()) == others);
    }
}

// The one that loads isn't disturbed by it, whichever it is.
TEST(deleting_one_while_the_other_loads) {
    for (const bool lists : {true, false}) {
        Shelves psp;
        psp.restart().choose(lists ? allLists : allCovers).agree();
        psp.settle();
        psp.choose(lists ? allCovers : allLists).agree();
        psp.until(lists ? pictures : orders, 3);
        psp.keys_to(lists ? deleteLists : deleteCovers);
        for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key);
        while (psp.app->work(Worker::Jobs)) {}
        CHECK((lists ? psp.lists() : psp.covers()).empty() && psp.the(lists ? allCovers : allLists).ends_with("%"));
        psp.settle();
        CHECK(psp.the(lists ? allCovers : allLists) == "Done");
        CHECK(lists ? psp.has_covers() : psp.has_lists() && psp.covers().empty());
    }
}

TEST(disconnecting_deletes_both) {
    Shelves psp;
    psp.restart().choose(byBoth).agree();
    psp.until(pictures, 5);
    psp.press(Key::Back).go_to("Disconnect").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.view().title == "Your RomM server" && psp.lists().empty() && psp.covers().empty());
    CHECK(psp.choice("all-lists.txt") != "yes\n" && psp.choice("all-covers.txt") != "yes\n");
}

// Byte for byte, as the app without lists has written them. saved_covers_test.cpp compares the format itself with that app's.
TEST(saved_covers_from_before_are_left_alone) {
    Shelves psp;
    psp.restart().at(saveLists).press(Key::Ok);
    psp.choose(allCovers).agree();
    psp.settle();
    const auto before = psp.covers();
    for (const char* name : {"save-lists.txt", "all-lists.txt"}) psp.files.files.erase(data + "/" + name);
    std::erase_if(psp.files.files, [](const auto& file) { return file.first.starts_with(data + "/lists/"); });
    int writes = 0;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (path.starts_with(data + "/covers/") && (call == "append" || call == "append_at" || call == "write_atomic" || call == "remove" || call == "truncate" || call == "rename")) ++writes;
    };
    psp.restart().open_library();
    psp.choose(allLists).agree();
    psp.settle();
    psp.at(deleteLists).press({Key::Ok, Key::Right, Key::Ok});
    psp.restart().open_library();
    CHECK(writes == 0 && psp.covers() == before && psp.site.count(pictures) == 61);
}

TEST(no_server_for_either) {
    Shelves psp;
    psp.restart().choose(byBoth).agree();
    psp.until(orders, 3);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.pass(400);
    CHECK(psp.the(allLists).starts_with("Stopped, ") && psp.the(allCovers).starts_with("Stopped, ") && psp.view().warns && !psp.view().working);
    CHECK(has(psp.view().message, "The game lists stopped because the server doesn't answer."));
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.the(allCovers) == "Done");
}

TEST_MAIN
