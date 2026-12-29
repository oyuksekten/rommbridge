// RomM's collections on Home, their lists of games, and "Select all". All names are made up.
#include "../short_memory.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

struct Library : Psp {
    explicit Library(bool any = true) {
        packCover = [](const std::string& file, bool&) { return file; };
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":9},
            {"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1},{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":2}])";
        add("Delta", 1000, "snes", ".sfc");
        add("Epsilon", 1000, "ps3");
        for (Game& game : site.games) game.collections = {"3"};
        by_name("Gamma").collections = {"4"};
        by_name("Alpha").smartCollections = {"3"};
        if (any) tell();
    }
    void tell() {
        site.collections = R"([{"id":4,"name":"zero","rom_count":1,"rom_ids":[13],"created_at":"2026-01-01"},
            {"id":3,"name":"Best","rom_count":4,"is_favorite":true,"created_at":"2026-01-02"}])";
        site.smartCollections = R"([{"id":3,"name":"New ones","rom_count":1,"created_at":"2026-01-03"}])";
    }
    Game& by_name(const std::string& name) { return *std::ranges::find(site.games, name, &Game::name); }
    // As many more games, all of them in the collection 3.
    void add_many(int count) {
        for (int i = 0; i < count; ++i) {
            add("Many " + std::to_string(1000 + i), 1000);
            site.games.back().collections = {"3"};
        }
    }
    bool has_tile() const { return std::ranges::contains(view().tiles, "Collections", &Tile::name); }
    Library& open(const std::string& name = "") {
        while (view().kind != Kind::Home) press(Key::Back);
        go_to_tile("Collections").press(Key::Ok);
        CHECK(view().title == "Collections" && view().kind == Kind::Rows);
        if (name.empty()) return *this;
        go_to(name).press(Key::Ok);
        CHECK(view().title == name && view().kind == Kind::Library);
        return *this;
    }
    Library& again(bool online = true) {
        app->stop();
        while (app->work(Worker::Jobs)) {}
        online ? site.nets.clear() : void(site.nets[origin] = rb::Net::Offline);
        ++clock;
        start();
        return *this;
    }
    int asked() { return site.count("/api/collections"); }
    Strings names() const {
        Strings all;
        for (const Cell& cell : view().cells) all.push_back(cell.loaded ? cell.name : "?");
        return all;
    }
    size_t ticked() const { return static_cast<size_t>(std::ranges::count(view().cells, true, &Cell::selected)); }
    std::string select_key() const { return label(view(), Key::Sort); }
    int kept(const std::string& part) const {
        return static_cast<int>(std::ranges::count_if(files.files, [&](const auto& file) { return has(file.first, part); }));
    }
};
const Strings best = {"Alpha", "Beta", "Delta", "Epsilon"};
const std::string notThere = "This collection isn't in RomM any more.", notAllowed = "This PSP may not see your collections any more. Pair again to see them.";
const std::string hasChanged = "The collection has changed. Select the games again.";
const rb::Reply forbidden{403, R"({"detail":"Forbidden"})"};

}  // namespace

TEST(the_tile_and_the_page) {
    Library psp;
    psp.start();
    CHECK(psp.has_tile() && psp.asked() == 2);
    const View home = psp.view();
    CHECK(home.tiles.at(0).name == "My games" && home.tiles.at(1).name == "Collections" && home.tiles[1].detail == "3 collections" && home.cursor == 0);
    psp.open();
    CHECK(psp.row_texts() == Strings({"Best", "New ones", "zero"}) && psp.view().message.empty());
    CHECK(psp.view().rows[0].detail == "4 games" && psp.view().rows[1].detail == "Smart, 1 game" && label(psp.view(), Key::Ok) == "Open");
    CHECK(psp.asked() == 4);  // what is known is there at once, and then the server's
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.at(static_cast<size_t>(psp.view().cursor)).name == "Collections");
}
TEST(without_any_there_is_no_tile) {
    Library psp(false);
    psp.start();
    CHECK(!psp.has_tile() && psp.asked() == 2);
    psp.pass(200);
    CHECK(psp.asked() == 2);
    psp.open_settings();
    CHECK(!has(all_text(psp.view()), "Collections"));
}
TEST(the_games_of_one) {
    Library psp;
    psp.start();
    psp.open("Best");
    CHECK(psp.names() == best && psp.view().detail == "4 games" && psp.view().message.empty());
    CHECK(psp.view().cells[0].console == "PSP" && psp.view().cells[2].console == "Super Nintendo" && psp.view().cells[3].state == "Can't be downloaded");
    CHECK(psp.view().letters == "ABDE");
    CHECK(!has(psp.site.asked.back().url, "platform_ids"));
    // Back at the same row, and nobody asks the server again.
    const int asked = psp.asked();
    psp.press(Key::Back);
    CHECK(psp.view().title == "Collections" && psp.row_at_cursor() == "Best" && psp.asked() == asked);
    psp.go_to("New ones").press(Key::Ok);
    CHECK(psp.names() == Strings{"Alpha"});
    psp.press(Key::Back);
    CHECK(psp.row_at_cursor() == "New ones");
    psp.press(Key::Back);
    // The other lists are as before.
    psp.open_library();
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Gamma"}) && psp.select_key() == "Filter");
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Home);
}
TEST(the_order_is_always_by_name) {
    Library psp;
    psp.put(data + "/sort.txt", "name-down\n");
    psp.start();
    psp.open("Best");
    CHECK(psp.names() == best && !psp.view().fromZ);
}
TEST(a_search_in_one) {
    Library psp;
    psp.start();
    psp.open("Best").press(Key::Search).type("eta");
    CHECK(psp.names() == Strings{"Beta"} && psp.view().title == "Search: eta" && psp.select_key().empty());
    psp.press(Key::Back);
    CHECK(psp.names() == best && psp.view().title == "Best");
}
TEST(a_server_without_an_order) {
    Library psp;
    psp.site.idIndex = false;
    psp.start();
    psp.open("Best");
    CHECK(psp.names() == best && psp.select_key().empty() && psp.view().message.empty());
}

// ---- What is kept

TEST(without_a_server) {
    Library psp;
    psp.start();
    psp.open("Best");
    psp.again(false);
    CHECK(psp.has_tile());
    psp.open();
    CHECK(psp.row_texts() == Strings({"Best", "New ones", "zero"}));
    psp.go_to("Best").press(Key::Ok);
    CHECK(psp.names() == best && has(psp.view().bar, "Saved list"));
    // One that was never open.
    psp.press(Key::Back).go_to("zero").press(Key::Ok);
    CHECK(psp.view().cells.empty() && has(psp.view().message, "can't be reached") && !has(psp.view().message, "order"));
    CHECK(label(psp.view(), Key::Ok) == "Try again");
    // The smart one has the number of "Best".
    psp.press(Key::Back).go_to("New ones").press(Key::Ok);
    CHECK(psp.view().cells.empty());
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.names() == Strings{"Alpha"} && psp.asked() > 4);
}
TEST(saved_and_changed_since) {
    Library psp;
    psp.start();
    psp.open("Best");
    psp.by_name("Alpha").name = "Alpha 2";
    psp.by_name("Alpha 2").changed = "2026-05-05T00:00:00+00:00";
    psp.by_name("Beta").collections = {};
    psp.by_name("Gamma").collections = {"3"};
    psp.again().open("Best");
    CHECK(psp.names() == Strings({"Alpha 2", "Gamma", "Delta", "Epsilon"}));
    psp.again(false).open("Best");
    CHECK(psp.names() == Strings({"Alpha 2", "Gamma", "Delta", "Epsilon"}));
}
TEST(nothing_is_kept_without_the_setting) {
    Library psp;
    psp.start().press(Key::NextTab);
    psp.at(saveLists).press(Key::Ok);
    const int before = psp.kept("/lists/");
    psp.press({Key::Back, Key::Back});
    psp.open("Best");
    CHECK(psp.names() == best && psp.kept("/lists/") == before);
}
// The server gives the number of a deleted collection to another one.
TEST(another_one_with_the_same_number) {
    Library psp;
    psp.start();
    psp.open("Best");
    CHECK(psp.kept("/c3-") >= 2);
    psp.site.collections = R"([{"id":3,"name":"Other","rom_count":1,"created_at":"2026-07-07"}])";
    for (Game& game : psp.site.games) game.collections = {};
    psp.by_name("Gamma").collections = {"3"};
    psp.again();
    CHECK(psp.view().tiles.at(1).detail == "2 collections" && psp.kept("/c3-") == 0);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.open("Other");
    CHECK(psp.view().cells.empty());
}
TEST(a_deleted_one) {
    Library psp;
    psp.start();
    psp.open("zero");
    psp.press(Key::Back);
    // Deleted while the page is open, and the server says so only after it was opened.
    psp.site.collections = R"([{"id":3,"name":"Best","rom_count":4,"created_at":"2026-01-02"}])";
    psp.by_name("Gamma").collections = {};
    CHECK(psp.row_at_cursor() == "zero");
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Home && psp.view().message == notThere);
    psp.open();
    CHECK(psp.row_texts() == Strings({"Best", "New ones"}) && psp.kept("/c4-") == 0);
}
TEST(a_press_for_what_was_there_a_moment_ago) {
    Library psp;
    psp.start();
    psp.go_to_tile("Collections");
    psp.app->key(Key::Ok);
    psp.app->key(Key::Down);
    psp.app->key(Key::Down);
    CHECK(psp.row_at_cursor() == "zero");
    psp.site.collections = "[]";
    psp.settle();
    CHECK(psp.row_texts() == Strings{"New ones"});
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Collections");
    psp.press(Key::Ok);
    CHECK(psp.view().title == "New ones");
}
TEST(the_last_one_is_deleted) {
    Library psp;
    psp.start();
    psp.go_to_tile("Collections");
    psp.site.collections = psp.site.smartCollections = "[]";
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Collections" && psp.view().rows.empty() && psp.view().message == "You have no collections in RomM.");
    psp.press({Key::Ok, Key::Back});
    CHECK(psp.view().kind == Kind::Home && !psp.has_tile());
}
TEST(the_player_goes_on_while_the_server_is_asked) {
    Library psp;
    psp.start();
    psp.open();
    psp.go_to("Best");
    psp.app->key(Key::Ok);
    {
        Held held(psp);  // the order of the games
        psp.app->key(Key::Back);
        psp.app->key(Key::Back);
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        held.release();
    }
    psp.settle();
    CHECK(psp.view().title == "PSP" && psp.names() == Strings({"Alpha", "Beta", "Gamma"}));
    psp.again(false).open_library();
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Gamma"}));
}

// ---- The right to see them

TEST(paired_without_the_right) {
    Library psp;
    psp.site.replies["/api/collections"] = {403, R"({"detail":"Forbidden"})"};
    psp.start();
    CHECK(psp.view().kind == Kind::Home && !psp.has_tile() && !psp.view().asks && psp.view().message.empty() && psp.asked() == 1);
    psp.pass(200);
    CHECK(psp.asked() == 1);
    psp.open_library();
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Gamma"}));
    psp.to_tab("Settings");
    CHECK(row(psp.view(), "Collections").detail == "Pair again to see them");
    // The player pairs again.
    psp.go_to("Disconnect").press(Key::Ok).go_to("Disconnect").press(Key::Ok);
    psp.site.replies.clear();
    psp.site.polls = {"approved"};
    psp.press(Key::Ok).type("romm.example.com");
    psp.pass(6);
    CHECK(psp.view().kind == Kind::Home && psp.has_tile());
    psp.open_settings();
    CHECK(!has(all_text(psp.view()), "Collections"));
}
TEST(the_right_is_taken_back) {
    Library psp;
    psp.start();
    psp.open("Best");
    psp.site.replies["/api/collections"] = {403, R"({"detail":"Forbidden"})"};
    psp.again();
    CHECK(!psp.has_tile() && psp.kept("/c3-") == 0);
    psp.again(false);
    CHECK(!psp.has_tile());
}
TEST(the_right_is_taken_back_while_the_page_is_open) {
    Library psp;
    psp.start();
    psp.go_to_tile("Collections");
    psp.site.replies["/api/collections"] = {403, R"({"detail":"Forbidden"})"};
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Collections" && psp.view().rows.empty() && has(psp.view().message, "Pair again to see them."));
}
TEST(another_failure_changes_nothing) {
    for (const rb::Reply& reply : {rb::Reply{500, ""}, rb::Reply{401, "{}"}, rb::Reply{403, "<html></html>"}}) {
        Library psp;
        psp.start();
        psp.site.replies["/api/collections"] = reply;
        psp.again();
        CHECK(psp.has_tile() && !psp.view().asks && psp.view().message.empty());
        const int asked = psp.asked();
        psp.pass(30);
        CHECK(psp.asked() == asked);
        psp.site.replies.clear();
        psp.pass(40);
        CHECK(psp.asked() == asked + 2);
    }
}
// The same answer would come again.
TEST(an_answer_of_no_use_is_asked_for_once) {
    for (const rb::Reply& reply : {rb::Reply{404, "{}"}, rb::Reply{200, "{}"}, rb::Reply{0, ""}}) {
        Library psp;
        psp.start();
        if (reply.status == 0) psp.site.nets[origin + "/api/collections"] = rb::Net::TooLarge;
        else psp.site.replies["/api/collections"] = reply;
        psp.app->stop();
        while (psp.app->work(Worker::Jobs)) {}
        ++psp.clock;
        psp.start();
        CHECK(psp.has_tile() && psp.view().message.empty());
        const int asked = psp.asked();
        psp.pass(200);
        psp.open();
        CHECK(psp.row_texts() == Strings({"Best", "New ones", "zero"}));
        psp.press(Key::Back);
        psp.pass(200);
        CHECK(psp.asked() == asked);
        psp.site.replies.clear();
        psp.site.nets.clear();
        psp.app->network_back();
        psp.settle();
        CHECK(psp.asked() == asked + 2);
    }
}
// Home has no console with games, and all the same there can be collections.
TEST(a_library_without_games) {
    for (const bool allowed : {true, false}) {
        Library psp;
        psp.site.games.clear();
        psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":0}])";
        if (!allowed) psp.site.replies["/api/collections"] = forbidden;
        psp.start();
        CHECK(psp.asked() == (allowed ? 2 : 1) && psp.has_tile() == allowed);
        if (allowed) {
            psp.open("Best");
            CHECK(psp.view().cells.empty() && psp.view().message == "This collection has no games.");
            psp.press(Key::Back);
            CHECK(psp.view().title == "Collections" && psp.row_at_cursor() == "Best");
        } else {
            psp.open_settings();
            CHECK(row(psp.view(), "Collections").detail == "Pair again to see them");
        }
    }
}
// Perhaps with another account of the same server.
TEST(a_new_pairing_with_the_same_server) {
    for (const bool removes : {true, false}) {
        Library psp;
        psp.start();
        psp.open("Best");
        psp.press({Key::Back, Key::Back});
        psp.open_library();
        const int consoles = psp.kept("/10-");
        CHECK(psp.kept("/c3-") > 0 && psp.kept("/collections") == 1 && consoles > 0);
        psp.site.replies["/api/"] = {401, "{}"};
        psp.again();
        CHECK(psp.view().title == "Sign in to RomM again");
        psp.site.replies.clear();
        psp.site.replies["/api/collections"] = {500, ""};
        psp.site.polls = {"approved"};
        if (!removes)
            psp.files.before = [&psp](std::string_view call, const std::string& path) {
                if (call == "remove" && has(path, "/c3-")) psp.files.failAt = psp.files.calls + 1;
            };
        if (psp.view().rows.empty()) psp.press(Key::Ok);
        psp.pass(6);
        CHECK(psp.view().kind == Kind::Home && !psp.has_tile() && psp.kept("/collections") == 0 && psp.kept("/10-") == consoles);
        CHECK((psp.kept("/c3-") == 0) == removes);
        psp.files.before = nullptr;
        psp.pass(70);
        CHECK(!psp.has_tile() && psp.kept("/c3-") == 0);
        psp.again(false);
        CHECK(!psp.has_tile());
        psp.site.replies.clear();
        psp.again();
        CHECK(psp.has_tile());
    }
}
// Also when nothing new is to be saved.
TEST(copies_go_without_the_setting) {
    for (const bool refused : {true, false}) {
        Library psp;
        psp.start();
        psp.open("zero");
        psp.press(Key::Back).go_to("Best").press(Key::Ok);
        psp.press({Key::Back, Key::Back});
        psp.at(saveLists).press(Key::Ok);
        psp.press({Key::Back, Key::Back});
        if (refused) psp.site.replies["/api/collections"] = forbidden;
        else psp.site.collections = R"([{"id":3,"name":"Best","rom_count":4,"created_at":"2026-01-02"},{"id":8,"name":"New","rom_count":0}])";
        psp.again();
        CHECK(psp.kept("/c4-") == 0 && (psp.kept("/c3-") == 0) == refused);
        psp.again(false);
        CHECK(psp.has_tile() != refused);
        if (refused) continue;
        psp.open();
        CHECK(psp.row_texts() == Strings({"Best", "New ones"}));  // nothing new was saved
    }
}
TEST(a_copy_that_could_not_be_deleted) {
    for (const bool restart : {true, false}) {
        Library psp;
        psp.start();
        psp.open("zero");
        CHECK(psp.kept("/c4-") > 0);
        psp.site.collections = R"([{"id":3,"name":"Best","rom_count":4,"created_at":"2026-01-02"}])";
        psp.files.before = [&psp](std::string_view call, const std::string& path) {
            if (call == "remove" && has(path, "/c4-")) psp.files.failAt = psp.files.calls + 1;
        };
        psp.again();
        CHECK(psp.kept("/c4-") > 0 && psp.view().tiles.at(1).detail == "2 collections");
        psp.files.before = nullptr;
        if (restart) psp.again();
        else psp.pass(70);
        CHECK(psp.kept("/c4-") == 0);
        psp.again(false).open();
        CHECK(psp.row_texts() == Strings({"Best", "New ones"}));
    }
}
TEST(a_damaged_list_loses_no_copies_that_are_gone) {
    Library psp;
    psp.start();
    psp.open("zero");
    psp.press(Key::Back).go_to("Best").press(Key::Ok);
    for (auto& [path, file] : psp.files.files)
        if (path.ends_with("/collections")) file.data[7] ^= 1;
    psp.site.collections = R"([{"id":3,"name":"Best","rom_count":4,"created_at":"2026-01-02"}])";
    psp.again();
    CHECK(psp.kept("/c4-") == 0 && psp.kept("/c3-") > 0);
}
// The smart ones come last, so they are cut off. That doesn't mean that they are gone.
// As RomM 5.5.2 answers when it has made the favourites itself.
TEST(favourites_without_a_name) {
    Library psp;
    psp.site.collections = R"([{"id":3,"name":"","rom_count":4,"is_favorite":true,"created_at":"2026-01-02"},
        {"id":4,"name":"zero","rom_count":1,"created_at":"2026-01-01"}])";
    psp.site.smartCollections = "[]";
    psp.start();
    CHECK(psp.has_tile());
    psp.open("RomM favourites");
    CHECK(psp.names() == best);
    psp.open("zero");
    // And from the copy.
    psp.again(false);
    CHECK(psp.has_tile());
    psp.open("RomM favourites");
}
TEST(more_collections_than_are_shown) {
    Library psp;
    psp.start();
    psp.open("New ones");
    CHECK(psp.kept("/s3-") > 0);
    std::string many;
    for (int i = 0; i < 1000; ++i) many += (i ? "," : "") + (R"({"id":)" + std::to_string(100 + i)) + R"(,"name":"One","rom_count":1,"created_at":"2026-01-01"})";
    psp.site.collections = "[" + many + "]";
    psp.press(Key::Back).go_to("New ones");
    psp.app->network_back();
    psp.settle();
    psp.again();
    CHECK(psp.view().tiles.at(1).detail == "1000 collections" && psp.kept("/s3-") > 0);
}

// ---- The open one is known by its kind, number and time, and its order by its games

namespace {
// "Best" is open from the copy, and the server hasn't been asked for anything since.
struct Opened : Library {
    explicit Opened(bool hasBeta = false) {
        by_name("Beta").files.at(0).size = 400'000;
        if (hasBeta) put("ms0:/ISO/Beta.iso", an_iso("", 400'000));
        start();
        open("Best");
        again().open();
        go_to("Best");
        app->key(Key::Ok);
        for (int i = 0; i < 9 && names() != best; ++i) app->work(Worker::Jobs);
        CHECK(names() == best);
    }
    // Before the server is asked.
    void select_all_first() {
        const size_t asked = site.asked.size();
        app->key(Key::Sort);
        for (int i = 0; i < 9 && ticked() == 0; ++i) app->work(Worker::Jobs);
        CHECK(ticked() == 3 && site.asked.size() == asked);
    }
    // During the next request for the order of the games.
    void while_ordered(std::function<void()> what) {
        site.whileAsked = [this, what = std::move(what), done = false](const rb::Request& request) mutable {
            if (!has(request.url, "/api/roms?") || has(request.url, "rom_ids=") || std::exchange(done, true)) return true;
            what();
            return true;
        };
    }
    void replace_beta() {
        by_name("Beta").collections = {};
        by_name("Gamma").collections = {"3"};
    }
};
const Strings after = {"Alpha", "Gamma", "Delta", "Epsilon"};
}  // namespace

TEST(all_are_selected_while_the_order_is_asked_for) {
    for (const bool before : {true, false}) {
        Opened psp;
        psp.replace_beta();
        if (before) {
            psp.select_all_first();
        } else {
            psp.while_ordered([&psp] { psp.app->key(Key::Sort); });
        }
        psp.settle();
        CHECK(psp.names() == after && psp.ticked() == 0 && psp.view().bar.find("game") == std::string::npos);
        CHECK(psp.view().message == hasChanged && psp.select_key() == "Select all");
        psp.press(Key::Sort);
        CHECK(psp.ticked() == 3 && psp.select_key() == "Select none");
        psp.press({Key::Downloads, Key::Ok});
        psp.download().download().download();
        CHECK(psp.holds("ms0:/ISO/Alpha.iso") && psp.holds("ms0:/ISO/Gamma.iso") && !psp.holds("ms0:/ISO/Beta.iso"));
    }
}
TEST(an_order_that_stays_keeps_the_selection) {
    Opened psp;
    psp.select_all_first();
    psp.settle();
    CHECK(psp.ticked() == 3 && psp.select_key() == "Select none" && psp.view().message != hasChanged);
}
// What was chosen with the older selection doesn't go on.
TEST(a_download_and_a_deletion_of_an_older_order) {
    for (const bool deletion : {true, false})
        for (const bool open : {true, false}) {
            Opened psp(deletion);
            psp.press(Key::Sort);
            CHECK(psp.ticked() == 3);
            psp.app->key(Key::Downloads);
            if (deletion) {
                psp.keys_to("Delete from this PSP");
                psp.app->key(Key::Ok);
            }
            if (open) {
                psp.settle();
                CHECK(deletion ? row(psp.view(), "Delete").text == "Delete" : psp.view().title == "Ready to download");
            }
            psp.replace_beta();
            psp.app->network_back();
            psp.settle();
            CHECK(psp.names() == after && psp.view().title == "Best" && !psp.view().asks && psp.ticked() == 0);
            CHECK(!deletion || psp.holds("ms0:/ISO/Beta.iso"));
        }
}
TEST(the_open_one_is_gone_or_another_one_or_not_allowed) {
    for (const int what : {0, 1, 2})
        for (const int where : {0, 1, 2, 3, 4}) {
            Library psp;
            psp.start();
            psp.open("Best");
            psp.again();
            psp.site.collections = what == 0 ? "[]" : R"([{"id":3,"name":"Best","rom_count":1,"created_at":"2026-07-07"}])";
            if (what == 2) psp.site.replies["/api/collections"] = forbidden;
            psp.go_to_tile("Collections");
            psp.app->key(Key::Ok);  // asks the server again
            psp.app->key(Key::Ok);  // "Best"
            CHECK(psp.view().title == "Best");
            for (int i = 0; i < 9 && psp.names() != best; ++i) psp.app->work(Worker::Jobs);
            CHECK(psp.names() == best);
            if (where == 1) psp.app->key(Key::Ok);
            if (where == 2) psp.app->key(Key::Sort);
            if (where == 3) psp.app->key(Key::Search);
            if (where == 4) {
                psp.app->key(Key::Sort);
                for (int i = 0; i < 9 && psp.ticked() == 0; ++i) psp.app->work(Worker::Jobs);
                CHECK(psp.ticked() == 3);
                psp.app->key(Key::Downloads);
            }
            psp.settle();
            const std::string text = what == 2 ? notAllowed : notThere;
            CHECK(psp.view().kind == Kind::Home && psp.view().message == text && !psp.view().keyboard && psp.view().title != "Ready to download");
            CHECK(psp.view().bar.find("2 games") == std::string::npos);
            CHECK(psp.kept("/c3-") == 0 && psp.has_tile() == (what != 2));
            if (what != 1) continue;
            psp.open("Best");
            CHECK(psp.ticked() == 0 && psp.names() == best);  // as the server gives it, and with the new time
        }
}
TEST(the_open_one_goes_while_the_player_is_in_downloads) {
    Library psp;
    psp.start();
    psp.open("Best");
    psp.again(false).open("Best").press(Key::Downloads);
    CHECK(psp.view().title == "Downloads");
    psp.site.nets.clear();
    psp.site.replies["/api/collections"] = forbidden;
    psp.app->network_back();
    psp.pass(1);
    CHECK(psp.view().title == "Downloads" && psp.view().message != notAllowed);
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Home && psp.view().message == notAllowed && !psp.has_tile());
}

TEST(another_server) {
    Library psp;
    psp.start();
    CHECK(psp.has_tile());
    psp.ask_to_disconnect().go_to("Disconnect").press(Key::Ok);
    CHECK(psp.kept("/collections") == 0);
    psp.site.polls = {"approved"};
    psp.site.collections = psp.site.smartCollections = "[]";
    psp.press(Key::Ok).type("other.example.com");
    psp.pass(6);
    CHECK(psp.view().kind == Kind::Home && !psp.has_tile());
}

// Each allocation fails once while they are read from the copy or from the server. The page never opens another one than it shows.
TEST(short_of_memory_while_they_are_read) {
    for (const bool copy : {true, false}) {
        int failed = 0;
        for (int good = 0; good < 20'000; good += 1 + good / 20) {
            Library psp;
            psp.start();
            psp.open();
            if (copy) {
                psp.app->stop();
                while (psp.app->work(Worker::Jobs)) {}
                psp.site.nets[origin] = rb::Net::Offline;
                ++psp.clock;
                psp.make();
                psp.app->tick();
            } else {
                psp.press(Key::Back);
                psp.site.collections = R"([{"id":9,"name":"Another with a name that needs memory","rom_count":0,"created_at":"2026-02-01"}])";
                psp.go_to_tile("Collections");
                psp.app->key(Key::Ok);
            }
            {
                const ShortMemory memory(good);
                for (int i = 0; i < 40 && psp.app->work(Worker::Jobs); ++i) {}
            }
            const bool done = !ShortMemory::failed();
            psp.pass(130);  // it tries again by itself
            if (copy) psp.open();
            else while (psp.view().title != "Collections") psp.press(Key::Ok);
            const Strings all = copy ? Strings({"Best", "New ones", "zero"}) : Strings({"Another with a name that needs memory", "New ones"});
            CHECK(psp.row_texts() == all);
            if (!copy) {
                psp.go_to("New ones").press(Key::Ok);
                CHECK(psp.view().title == "New ones" && psp.names() == Strings{"Alpha"});
            }
            if (done) break;
            ++failed;
        }
        CHECK(failed > 10);
    }
}

// The page never keeps what the server has taken away, and shows what there is once there is memory again.
TEST(short_of_memory_while_the_page_changes) {
    int failed = 0;
    for (int good = 0; good < 20'000; ++good) {
        Library psp;
        psp.start();
        psp.go_to_tile("Collections");
        psp.app->key(Key::Ok);
        psp.site.replies["/api/collections"] = forbidden;
        {
            const ShortMemory memory(good);
            psp.app->work(Worker::Jobs);
        }
        const bool done = !ShortMemory::failed();
        psp.pass(3);
        CHECK(psp.view().title == "Collections" || psp.view().kind == Kind::Home);
        if (psp.view().title == "Collections" && !psp.view().rows.empty()) {  // then it is asked for again, and Home still has the tile
            psp.pass(60);
        }
        CHECK(psp.view().rows.empty() && !psp.has_tile());
        CHECK(has(psp.view().message, "Pair again to see them."));
        if (done) break;
        ++failed;
    }
    CHECK(failed > 10);
}

// ---- Select all

TEST(all_of_one_are_selected) {
    Library psp;
    psp.start();
    psp.open("Best");
    CHECK(psp.select_key() == "Select all");
    psp.press(Key::Sort);
    CHECK(psp.ticked() == 3 && psp.view().message == "1 game is left out: this PSP can't use its console." && psp.select_key() == "Select none");
    CHECK(has(psp.view().bar, "3 games"));
    // The usual page says it too.
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "Ready to download" && psp.view().message == "1 game is left out: this PSP can't use its console.");
    CHECK(psp.view().rows.at(0).text == "Download 3 games");
    psp.press(Key::Back).press(Key::Sort);
    CHECK(psp.ticked() == 0 && psp.select_key() == "Select all" && psp.view().message.empty());
    // Of a part of them it says nothing.
    psp.press(Key::Sort);
    psp.to_game("Alpha").press(Key::Select);
    CHECK(psp.ticked() == 2 && psp.select_key() == "Select all");
    psp.press(Key::Downloads);
    CHECK(psp.view().rows.at(0).text == "Download 2 games" && psp.view().message.empty());
    psp.press(Key::Back).press(Key::Sort).press({Key::Downloads, Key::Ok});
    psp.download().download().download();
    CHECK(psp.holds("ms0:/ISO/Alpha.iso") && psp.holds("ms0:/ISO/Beta.iso"));
}
TEST(a_game_that_this_psp_cannot_use) {
    Library psp;
    psp.start();
    psp.open("Best");
    psp.to_game("Epsilon").press(Key::Select);
    CHECK(psp.ticked() == 0 && psp.view().message == "Not supported on the PSP yet");
    psp.press(Key::Sort);
    CHECK(psp.ticked() == 3 && psp.select_key() == "Select none");
    psp.to_game("Alpha").press(Key::Select);
    CHECK(psp.ticked() == 2 && psp.select_key() == "Select all");
}
TEST(nothing_is_left_out_after_select_none) {
    Library psp;
    psp.start();
    psp.open("Best").press(Key::Sort).press(Key::Sort);
    psp.select({"Alpha", "Beta", "Delta"});
    psp.press(Key::Downloads);
    CHECK(psp.view().rows.at(0).text == "Download 3 games" && psp.view().message.empty());
}
TEST(the_page_comes_also_for_one_game) {
    Library psp;
    psp.start();
    psp.open("zero").press(Key::Sort).press(Key::Downloads);
    CHECK(psp.view().title == "Ready to download" && psp.view().message.empty());
    // One that can't be read.
    psp.press({Key::Back, Key::Back});
    psp.by_name("Alpha").collections = {"4"};
    psp.site.monster = psp.by_name("Alpha").id;
    psp.go_to("zero").press(Key::Ok).press(Key::Sort);
    CHECK(psp.ticked() == 1 && psp.view().message == "1 game couldn't be read.");
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "Ready to download" && psp.view().message == "1 game couldn't be read.");
    // Not for one that the player selects.
    psp.press({Key::Back, Key::Sort});
    psp.to_game("Gamma").press({Key::Select, Key::Downloads});
    CHECK(psp.view().title == "Downloads" && psp.view().rows.size() == 1);
}
TEST(without_room_for_all) {
    Library psp;
    psp.start();
    psp.files.space = rb::spareBytes + 1500;
    psp.open("Best").press(Key::Sort).press(Key::Downloads);
    CHECK(psp.view().title == "Make room" && psp.view().message.starts_with("1 game is left out: this PSP can't use its console.") &&
          !has(psp.view().message, "they are here"));
}
TEST(a_thousand_games) {
    Library psp;
    psp.add_many(1000);
    psp.start();
    psp.open("Best");
    CHECK(psp.view().detail == "1,004 games" || psp.view().detail == "1004 games");
    const int before = psp.site.count("rom_ids=");
    psp.press(Key::Sort);
    CHECK(has(psp.view().bar, "1003 games") || has(psp.view().bar, "1,003 games"));
    CHECK(psp.site.count("rom_ids=") - before <= 41);
    // Then they are saved, and the server isn't needed.
    psp.press(Key::Sort);
    psp.site.nets[origin] = rb::Net::Offline;
    const int asked = psp.site.count("rom_ids=");
    psp.press(Key::Sort);
    CHECK(has(psp.view().bar, "1003 games") || has(psp.view().bar, "1,003 games"));
    CHECK(psp.site.count("rom_ids=") == asked);
}
TEST(back_while_it_selects) {
    Library psp;
    psp.add_many(60);
    psp.start();
    psp.open("Best");
    psp.app->key(Key::Sort);
    {
        Held held(psp);
        CHECK(has(psp.view().message, "Selecting the games: ") && has(psp.view().message, " of 64 games") && psp.ticked() == 0);
        psp.app->key(Key::Back);
        held.release();
    }
    psp.settle();
    CHECK(psp.view().title == "Collections");
    psp.press(Key::Ok);
    CHECK(psp.ticked() == 0 && psp.view().message.empty());
}
TEST(the_app_ends_while_it_selects) {
    Library psp;
    psp.add_many(200);
    psp.start();
    psp.open("Best");
    const int asked = psp.site.count("rom_ids=");
    int writes = 0;
    psp.app->key(Key::Sort);
    psp.site.whileAsked = [&](const rb::Request&) {
        psp.app->stop();
        psp.files.before = [&](std::string_view call, const std::string& path) { writes += call == "append" && has(path, "/lists/"); };
        return true;
    };
    psp.app->work(Worker::Jobs);
    psp.files.before = nullptr;
    CHECK(psp.site.count("rom_ids=") <= asked + 1 && writes == 0 && psp.ticked() == 0);
}
TEST(the_server_is_away_while_it_selects) {
    Library psp;
    psp.add_many(60);
    psp.start();
    psp.open("Best");
    psp.site.nets[origin] = rb::Net::Offline;
    psp.press(Key::Sort);
    CHECK(has(psp.view().message, "The games couldn't be selected.") && psp.ticked() == 0 && psp.select_key() == "Select all");
    psp.site.nets.clear();
    psp.press(Key::Sort);
    CHECK(psp.ticked() > 0 && psp.select_key() == "Select none");
}
TEST(short_of_memory_while_it_selects) {
    Library psp;
    psp.add_many(30);
    psp.start();
    psp.open("Best");
    int failed = 0;
    for (int good = 0; good < 20'000; good += 1 + good / 7) {
        psp.app->key(Key::Sort);
        {
            const ShortMemory memory(good);
            psp.app->work(Worker::Jobs);
        }
        const bool done = !ShortMemory::failed();
        psp.settle();
        if (done) break;
        ++failed;
        CHECK(psp.view().title == "Best" && psp.view().cells.size() > 0);
        if (psp.select_key() == "Select none") psp.press(Key::Sort);  // it went on with less
        CHECK(psp.select_key() == "Select all" && psp.ticked() == 0);
    }
    CHECK(failed > 10 && has(psp.view().bar, "33 games") && psp.select_key() == "Select none");
}
TEST(games_that_the_player_has_hidden) {
    Library psp;
    std::erase_if(psp.site.games, [](const Game& game) { return game.name == "Beta"; });  // RomM still counts it
    psp.start();
    psp.open();
    CHECK(psp.view().rows[0].detail == "4 games");
    psp.press(Key::Ok);
    CHECK(psp.names() == Strings({"Alpha", "Delta", "Epsilon"}) && psp.view().detail == "3 games");
    psp.press(Key::Sort);
    CHECK(psp.ticked() == 2 && psp.select_key() == "Select none");
}
TEST(only_games_of_other_consoles) {
    Library psp;
    for (Game& game : psp.site.games) game.collections = {};
    psp.by_name("Epsilon").collections = {"3"};
    psp.start();
    psp.open("Best").press(Key::Sort);
    CHECK(psp.ticked() == 0 && has(psp.view().message, "1 game is left out"));
}

TEST_MAIN
