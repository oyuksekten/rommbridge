// The player's favourites: the button on a game's page, the mark, the tile on Home and its list. All names are made up.
#include "../../core/source/disc_ids.hpp"
#include "../../core/source/favourites.hpp"
#include "../../core/source/played.hpp"
#include "../short_memory.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

const std::string favouritesFile = data + "/favourites.dat";

struct Fav : Psp {
    Fav() {
        startsGames = true;
        extraMemoryOff = [] { return false; };
        packCover = [](const std::string& file, bool&) { return file; };
        add("Kid", 1000, "snes", ".sfc");
    }
    // It was put there by hand, and is as large as RomM's.
    void put_game(const std::string& name) {
        for (Game& game : site.games)
            if (game.name == name) game.files[0].size = 40'000;
        put("ms0:/ISO/" + name + ".iso", an_iso("", 40'000));
    }
    Fav& begin() {
        start();
        return *this;
    }
    void end() {
        app->stop();
        while (app->work(Worker::Jobs)) {}
    }
    void off(bool isOff = true) {
        site.nets.clear();
        if (isOff) site.nets[origin] = rb::Net::Offline;
    }
    Fav& again(bool online = true) {
        end();
        off(!online);
        ++clock;
        start();
        return *this;
    }
    Fav& home() {
        for (int i = 0; i < 6 && view().kind != Kind::Home; ++i) press(Key::Back);
        return *this;
    }
    Fav& open(const std::string& tile = "Favourites") {
        home();
        open_platform(tile);
        CHECK(view().title == tile && view().kind == Kind::Library);
        return *this;
    }
    // Without "Surprise me", which app_surprise_test.cpp is about.
    std::vector<Cell> games() const {
        std::vector<Cell> all = view().cells;
        std::erase_if(all, [](const Cell& cell) { return cell.id == rb::surpriseId; });
        return all;
    }
    Strings names() const {
        Strings all;
        for (const Cell& cell : games()) all.push_back(cell.name);
        return all;
    }
    Cell cell_of(const std::string& name) const {
        for (const Cell& cell : view().cells)
            if (cell.name == name) return cell;
        CHECK(!"no such game");
        return {};
    }
    Fav& to_page(const std::string& name) {
        to_game(name).press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == name);
        return *this;
    }
    // What the tile says, empty without one.
    std::string tile() {
        home();
        for (const Tile& tile : view().tiles)
            if (tile.name == "Favourites") return tile.detail;
        return "";
    }
    // On a game's page.
    bool marked() const { return view().cells.at(0).favourite; }
    Fav& change() {
        const bool before = marked();
        press(Key::Select);
        CHECK(marked() != before);
        return *this;
    }
    Fav& mark(const std::string& console, const std::string& name) {
        home();
        open_platform(console);
        to_page(name).change();
        return *this;
    }
};
bool holds_text(const View& view, const std::string& text) { return std::ranges::contains(view.rows, text, &Row::text); }

}  // namespace

TEST(square_on_a_games_page) {
    Fav psp;
    psp.begin();
    CHECK(psp.tile().empty());
    psp.open("PSP").to_page("Beta");
    CHECK(!psp.marked() && label(psp.view(), Key::Select) == "Favourite");
    psp.press(Key::Select);
    CHECK(psp.marked() && label(psp.view(), Key::Select) == "Remove favourite" && psp.view().message.empty());
    CHECK(psp.holds(favouritesFile) && !has(psp.files.files.at(favouritesFile).data, "romm.example"));
    psp.press(Key::Back);
    CHECK(psp.cell_of("Beta").favourite && !psp.cell_of("Alpha").favourite);
    CHECK(psp.tile() == "1 game");
    psp.open();
    CHECK(psp.names() == Strings({"Beta"}) && psp.view().detail == "1 game" && psp.view().cells[0].favourite && psp.view().cells[0].console == "PSP");

    // It goes again, and the tile with the last one.
    psp.to_page("Beta").press(Key::Select);
    CHECK(!psp.marked());
    psp.press(Key::Back);
    CHECK(psp.view().cells.empty() && has(psp.view().message, "There are no favourites yet") && !psp.view().waiting);
    CHECK(psp.tile().empty() && psp.again().tile().empty());
}

TEST(the_tile_is_behind_my_games) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").home();
    CHECK(psp.view().tiles.at(0).name == "My games" && psp.view().tiles.at(1).name == "Favourites" && psp.view().tiles.at(1).symbol == rb::RowIcon::Star);
    CHECK(psp.view().tiles.at(2).name == "PSP" && psp.view().total == 5);
}

// Neither the server nor the game on the stick is needed to see them, and its page offers the download when RomM is there.
TEST(a_favourite_that_is_not_here) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").mark("Super Nintendo", "Kid");
    psp.again(false);
    CHECK(psp.tile() == "2 games");
    psp.open();
    CHECK(psp.names() == Strings({"Beta", "Kid"}) && !psp.view().cells[0].onThisPs3 && psp.view().cells[1].console == "Super Nintendo");
    psp.to_page("Kid");
    CHECK(psp.marked() && !holds_text(psp.view(), "Play"));

    psp.again();
    psp.open().to_page("Beta");
    CHECK(holds_text(psp.view(), "Download"));
    psp.go_to("Download").press(Key::Ok).download();
    CHECK(psp.holds("ms0:/ISO/Beta.iso"));
    psp.open();
    CHECK(psp.cell_of("Beta").onThisPs3 && psp.cell_of("Beta").favourite && !psp.cell_of("Kid").onThisPs3);
    CHECK(holds_text(psp.to_page("Beta").view(), "Play"));
    CHECK(psp.open("My games").names() == Strings({"Beta"}) && psp.cell_of("Beta").favourite);
}

// While no other thread does anything: the player sees the change at once. An open list that shows favourites only is made again later.
TEST(the_mark_waits_for_nothing) {
    Fav psp;
    psp.begin();
    psp.open("PSP").to_page("Beta");
    psp.app->key(Key::Select);
    CHECK(psp.marked() && label(psp.view(), Key::Select) == "Remove favourite");
    psp.app->key(Key::Back);
    CHECK(psp.cell_of("Beta").favourite);
    psp.app->key(Key::Back);
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.at(1).name == "Favourites" && psp.view().tiles.at(1).detail == "1 game");
    psp.settle();
    psp.mark("PSP", "Alpha");
    psp.open().to_page("Beta");
    psp.app->key(Key::Select);
    CHECK(!psp.marked());
    psp.app->key(Key::Back);
    CHECK(psp.names() == Strings({"Alpha", "Beta"}) && !psp.cell_of("Beta").favourite);
    psp.settle();
    CHECK(psp.names() == Strings({"Alpha"}));
}

// Wherever the memory runs out, the marks, the tile and the file say the same in the end.
TEST(short_memory_at_the_button) {
    const auto agree = [](Fav& psp) {
        psp.pass(12);
        const bool marked = psp.marked();
        CHECK((label(psp.view(), Key::Select) == "Remove favourite") == marked);
        rb::Favourites kept;
        kept.take(*rb::read_favourites(psp.files));
        CHECK(kept.ids(rb::server_mark(origin)).size() == (marked ? 1 : 0) && psp.tile() == (marked ? "1 game" : ""));
        CHECK(psp.open("PSP").cell_of("Beta").favourite == marked);
    };
    for (const bool before : {false, true}) {
        int good = 0;
        for (bool failed = true; failed; ++good) {
            CHECK(good < 2000);
            Fav psp;
            psp.begin();
            psp.open("PSP").to_page("Beta");
            if (before) psp.change();
            {
                const ShortMemory memory(good);
                try {
                    psp.app->key(Key::Select);
                } catch (const std::bad_alloc&) {
                }
            }
            failed = ShortMemory::failed();
            agree(psp);
        }
        CHECK(good > 5);
    }
}

TEST(the_last_one_of_a_long_list_goes) {
    Fav psp;
    rb::Favourites many;
    many.take("");
    for (int i = 0; i < 60; ++i)
        many.add(rb::game_key(rb::server_mark(origin), 5000 + i), {.id = 5000 + i, .name = "Game " + std::to_string(100 + i), .platformSlug = "psp", .cover = "", .files = {}});
    CHECK(rb::write_favourites(psp.files, *many.to_write()));
    psp.begin();
    psp.open();
    const auto at_cursor = [&] { return psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).name; };
    const auto to_last = [&] {
        for (int i = 0; i < 70 && psp.view().first + psp.view().cursor + 1 < psp.view().total; ++i) psp.press(Key::Down);
    };
    to_last();
    CHECK(psp.view().total == 60 && at_cursor() == "Game 159" && psp.view().first > 0);
    for (int left = 59; left > 55; --left) {
        psp.press(Key::Ok);
        psp.change();
        psp.press(Key::Back);
        CHECK(psp.view().total == left && psp.view().first + psp.view().cursor < left);
        to_last();
        CHECK(at_cursor() == "Game " + std::to_string(99 + left));
    }
}

// The server gave the number of a game that is gone to one of another console.
TEST(another_game_with_the_same_number) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").mark("PSP", "Alpha").home();
    for (Game& game : psp.site.games)
        if (game.name == "Beta") game = {game.id, "Newcomer", "snes", {{game.id * 10, "Newcomer.sfc", 1000}}, true, "Newcomer.sfc"};
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":8},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":3}])";
    psp.again();
    psp.open_platform("Super Nintendo");
    CHECK(!psp.cell_of("Newcomer").favourite);
    psp.to_page("Newcomer");
    CHECK(!psp.marked() && label(psp.view(), Key::Select) == "Favourite");
    CHECK(psp.open().names() == Strings({"Alpha"}));
    psp.mark("Super Nintendo", "Newcomer");
    CHECK(psp.again().open().names() == Strings({"Alpha", "Newcomer"}));
}

// The same, and that game is on the stick and found by a search through all consoles, which loads its list page by page.
TEST(another_game_with_the_same_number_in_a_search) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").mark("PSP", "Alpha").home();
    for (Game& game : psp.site.games)
        if (game.name == "Beta") game = {game.id, "Newcomer", "snes", {{game.id * 10, "Newcomer.sfc", 1000}}, true, "Newcomer.sfc"};
    psp.put("ms0:/ROMs/snes/Newcomer.sfc", std::string(1000, 'x'));
    psp.again();
    psp.press(Key::Search).type("Newc");
    CHECK(psp.names() == Strings({"Newcomer"}) && !psp.cell_of("Newcomer").favourite);
    CHECK(psp.open().names() == Strings({"Alpha"}) && psp.tile() == "1 game");
}

// Its page is opened from Downloads, and the server that is paired now has another game with that number.
TEST(a_download_of_the_server_before) {
    Fav psp;
    psp.begin();
    psp.download_one("Beta").download();
    int beta = 0;
    for (const Game& game : psp.site.games)
        if (game.name == "Beta") beta = game.id;
    psp.end();
    rb::save_account(psp.files, {"https://other.example.com:443", "rmm_other", "device-9", std::string(32, 'a'), 40});
    psp.site.games = {{beta, "Other game", "psp", {{111, "Other.iso", 1000}}, true, "Other.iso"}};
    psp.start();
    psp.mark("PSP", "Other game").home();
    while (psp.view().title != "Downloads" || psp.view().rows.empty()) psp.press(Key::PreviousTab);
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Beta");
    for (const bool now : {true, false, true}) {
        CHECK(!psp.marked() == now && label(psp.view(), Key::Select) == (now ? "Favourite" : "Remove favourite"));
        psp.press(Key::Select);
    }
    CHECK(psp.marked());
    rb::Favourites kept;
    kept.take(*rb::read_favourites(psp.files));
    CHECK(kept.ids(rb::server_mark(origin)) == std::vector{beta} && kept.ids(rb::server_mark("https://other.example.com:443")) == std::vector{beta});
    CHECK(psp.open().names() == Strings({"Other game"}));
}

// In one run of the app. Before each step of the other threads the player can see and press only what is of the server that is paired now.
TEST(right_after_the_pairing_with_another_server) {
    Fav psp;
    psp.put_game("Alpha");
    psp.begin();
    psp.mark("PSP", "Alpha").mark("Super Nintendo", "Kid").home();
    psp.open("My games").to_page("Alpha").go_to("Play").press(Key::Ok);
    CHECK(psp.app->take_start());
    psp.again().home();
    CHECK(psp.view().tiles.at(0).name == "Continue");
    psp.to_tab("Settings").go_to("Disconnect").press(Key::Ok).go_to("Disconnect").press(Key::Ok);
    CHECK(psp.view().title == "Your RomM server");
    psp.site.polls = {"approved"};
    psp.site.games = {{12, "Other game", "snes", {{111, "Other.sfc", 1000}}, true, "Other.sfc"}};
    psp.press(Key::Ok);
    psp.app->text("https://other.example.com");
    int seen = 0;
    const auto look = [&] {
        const View now = psp.view();
        if (now.kind != Kind::Home) return;
        ++seen;
        // A file that was played is on the stick, whichever server has it: Continue comes back once that is known.
        for (const Tile& tile : now.tiles) CHECK(tile.name != "Favourites" && (seen > 1 || tile.name != "Continue"));
    };
    for (int second = 0; second < 8; ++second) {
        ++psp.clock;
        psp.app->tick();
        look();
        while (psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers)) look();
    }
    CHECK(seen > 1 && psp.tile().empty());
    // They are there for the first one.
    rb::Favourites kept;
    kept.take(*rb::read_favourites(psp.files));
    CHECK(kept.ids(rb::server_mark(origin)).size() == 2);
}

// The server before has refused its token, so its Home was open until then. The memory runs out anywhere in the pairing with the other one.
TEST(short_memory_at_the_pairing_with_another_server) {
    const std::string other = "https://other.example.com:443";
    int good = 0, homes = 0;
    for (bool failed = true; failed; ++good) {
        CHECK(good < 2000);
        Fav psp;
        psp.put_game("Alpha");
        psp.begin();
        psp.mark("PSP", "Alpha").mark("Super Nintendo", "Kid").home();
        psp.open("My games").to_page("Alpha").go_to("Play").press(Key::Ok);
        CHECK(psp.app->take_start());
        psp.again().home();
        CHECK(psp.view().tiles.at(0).name == "Continue");
        psp.site.replies["/api/roms?"] = {401, ""};
        psp.open_platform("Super Nintendo");
        CHECK(psp.view().title == "Sign in to RomM again");
        psp.site.replies.clear();
        psp.press(Key::Back);
        CHECK(psp.view().title == "Your RomM server");
        psp.site.polls.clear();
        psp.pair_with("https://other.example.com");
        psp.site.polls = {"approved", "approved", "approved"};
        const auto paired = [&] { return rb::load_account(psp.files).value().origin == other; };
        failed = false;
        for (int second = 0; second < 8 && !paired(); ++second) {
            ++psp.clock;
            psp.app->tick();
            const ShortMemory memory(good);
            psp.app->work(Worker::Jobs);
            failed = failed || ShortMemory::failed();
        }
        for (int i = 0; i < 4 && psp.view().kind != Kind::Home; ++i) psp.app->key(Key::Back);
        const View home = psp.view();
        if (home.kind != Kind::Home) continue;
        while (psp.view().title != "Settings") psp.app->key(Key::NextTab);
        if (!has(all_text(psp.view()), "other.example.com")) continue;  // it is still the server before
        ++homes;
        for (const Tile& tile : home.tiles) CHECK(tile.name != "Favourites" && tile.name != "Continue");
    }
    CHECK(good > 5 && homes > 1);
}

// The app closes at once, before anything has looked at the stick again.
TEST(another_stick_and_the_app_closes) {
    Fav psp;
    psp.begin();
    psp.open("PSP").to_page("Beta");
    psp.app->key(Key::Select);
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    psp.put(favouritesFile, "its own");
    psp.end();
    CHECK(psp.files.files.at(favouritesFile).data == "its own");
}

TEST(another_stick_at_saving_shows_the_note) {
    Fav psp;
    psp.begin();
    psp.open("PSP").to_page("Beta");
    psp.app->key(Key::Select);
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    psp.app->work(Worker::Jobs);
    CHECK(psp.view().message == "Favourites aren't saved yet.");
}

// While it can't be told whose stick this is, nothing on it is taken for the player's.
TEST(favourites_of_a_stick_that_nobody_knows) {
    const std::string id = data + "/install-id.txt";
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").end();
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path == favouritesFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.start();
    const auto first = psp.files.files;
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    rb::Favourites theirs;
    theirs.take("");
    theirs.add(rb::game_key(rb::server_mark(origin), 5000), {.id = 5000, .name = "Theirs", .platformSlug = "psp", .cover = "", .files = {}});
    psp.put(id, std::string(32, 'b'));
    CHECK(rb::write_favourites(psp.files, *theirs.to_write()));
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path == id) psp.files.failAt = psp.files.calls + 1;
    };
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(25);
    CHECK(psp.tile().empty());
    psp.files.files = first;
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.pass(25);
    CHECK(psp.tile() == "1 game");
    psp.mark("PSP", "Alpha").end();
    rb::Favourites kept;
    kept.take(*rb::read_favourites(psp.files));
    CHECK(kept.ids(rb::server_mark(origin)).size() == 2 && !kept.has(rb::game_key(rb::server_mark(origin), 5000)));
}

// Only the look at the id fails, and only once: they are there a little later.
TEST(the_id_cannot_be_read_for_a_moment) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").end();
    int left = 3;
    psp.make();
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path == data + "/install-id.txt" && left > 0 && left-- > 0) psp.files.failAt = psp.files.calls + 1;
    };
    psp.settle();
    psp.pass(25);
    CHECK(left == 0 && psp.tile() == "1 game");
}

TEST(another_name_in_romm_stays_a_favourite) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta");
    for (Game& game : psp.site.games)
        if (game.name == "Beta") game.name = "Beta II";
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":9},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
    psp.again();
    psp.open_platform("PSP");
    CHECK(psp.cell_of("Beta II").favourite);
    psp.press(Key::Back);
    CHECK(psp.open().names() == Strings({"Beta II"}));
    CHECK(psp.again(false).open().names() == Strings({"Beta II"}));
}

TEST(two_servers_with_the_same_ids) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").mark("Super Nintendo", "Kid").end();
    int kid = 0;
    for (const Game& game : psp.site.games)
        if (game.name == "Kid") kid = game.id;

    const auto games = psp.site.games;
    rb::save_account(psp.files, {"https://other.example.com:443", "rmm_other", "device-9", std::string(32, 'a'), 40});
    psp.site.games = {{kid, "Other game", "snes", {{111, "Other.sfc", 1000}}, true, "Other.sfc"}};
    psp.start();
    CHECK(psp.tile().empty());
    psp.open_platform("Super Nintendo");
    CHECK(!psp.cell_of("Other game").favourite);
    psp.mark("Super Nintendo", "Other game");
    CHECK(psp.open().names() == Strings({"Other game"}));
    psp.end();

    rb::save_account(psp.files, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
    psp.site.games = games;
    psp.start();
    CHECK(psp.open().names() == Strings({"Beta", "Kid"}));
}

TEST(own_games_can_be_favourites) {
    Fav psp;
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc"));
    psp.put("ms0:/PSP/GAME/Tool/EBOOT.PBP", an_eboot("MG", "", "A tool"));
    psp.begin();
    psp.mark("My games", "My disc");
    CHECK(label(psp.view(), Key::Select) == "Remove favourite");
    CHECK(psp.open("My games").cell_of("My disc").favourite && !psp.cell_of("A tool").favourite);
    CHECK(psp.again(false).tile() == "1 game" && psp.open().names() == Strings({"My disc"}));
    psp.to_page("My disc");
    CHECK(psp.marked() && psp.row_at_cursor() == "Play");

    // Without its file there is nothing to show, and it is one again when the file is back.
    const auto file = psp.files.files.extract("ms0:/ISO/Mine.iso").mapped();
    CHECK(psp.again().tile().empty());
    psp.files.files["ms0:/ISO/Mine.iso"] = file;
    CHECK(psp.again().tile() == "1 game");

    // RomM gets it later.
    psp.add("Mine", 1000);
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":10},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
    psp.again();
    psp.open_platform("PSP").press(Key::Back);
    CHECK(psp.open().names() == Strings({"Mine"}));
    rb::Favourites kept;
    kept.take(*rb::read_favourites(psp.files));
    CHECK(kept.own().empty() && kept.ids(rb::server_mark(origin)).size() == 1);
}

// Two at once, and the memory runs out somewhere in it.
TEST(short_memory_when_own_games_turn_out_to_be_romms) {
    int good = 0;
    for (bool failed = true; failed; good += 1 + good / 20) {
        CHECK(good < 100'000);
        Fav psp;
        psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc"));
        psp.put("ms0:/ISO/Second.iso", a_named_disc("My second"));
        psp.begin();
        psp.mark("My games", "My disc").mark("My games", "My second");
        psp.add("Mine", 1000);
        psp.add("Second", 1000);
        psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":11},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
        psp.again().home().go_to_tile("PSP");
        psp.app->key(Key::Ok);
        failed = false;
        for (bool more = true; more;) {
            {
                const ShortMemory memory(good);
                try {
                    more = psp.app->work(Worker::Jobs);
                } catch (const std::bad_alloc&) {
                    more = false;
                }
            }
            failed = failed || ShortMemory::failed();
        }
        psp.pass(25);
        CHECK(psp.open().names() == Strings({"Mine", "Second"}));
        rb::Favourites kept;
        psp.end();
        kept.take(*rb::read_favourites(psp.files));
        CHECK(kept.own().empty() && kept.ids(rb::server_mark(origin)).size() == 2);
    }
    CHECK(good > 5);
}

// The list of the favourites can't be made again. What else there is to do goes on.
TEST(short_memory_for_a_long_time) {
    const std::string played = data + "/played.dat";
    Fav psp;
    psp.put_game("Alpha");
    rb::Favourites many;
    many.take("");
    for (int i = 0; i < 400; ++i)
        many.add(rb::game_key(rb::server_mark(origin), 5000 + i), {.id = 5000 + i, .name = "Game " + std::to_string(100 + i), .platformSlug = "psp", .cover = "", .files = {}});
    CHECK(rb::write_favourites(psp.files, *many.to_write()));
    psp.begin();
    psp.pass(25);
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == played) psp.files.failAt = psp.files.calls + 1;
    };
    psp.open("My games").to_page("Alpha").go_to("Play").press(Key::Ok);
    CHECK(psp.app->take_start() && !psp.holds(played));
    psp.open().press(Key::Ok);
    psp.app->key(Key::Select);
    {
        const ShortMemory memory(0, 1500);
        psp.app->work(Worker::Jobs);  // the save right after the change
        psp.files.before = nullptr;
        psp.files.failAt = 0;
        CHECK(!psp.holds(played));
        for (int i = 0; i < 25; ++i) {
            ++psp.clock;
            psp.app->tick();
            for (int j = 0; j < 50 && psp.app->work(Worker::Jobs); ++j) {}
        }
    }
    CHECK(ShortMemory::failed() && psp.holds(played));
    psp.pass(12);
    psp.press(Key::Back);
    CHECK(psp.view().total == 399);
}

TEST(a_damaged_file_breaks_nothing) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").end();
    psp.files.files.at(favouritesFile).data[9] ^= 1;
    psp.start();
    CHECK(psp.tile().empty() && psp.view().tiles.size() == 4 && psp.view().message.empty());
    psp.mark("PSP", "Alpha");
    CHECK(psp.again().open().names() == Strings({"Alpha"}));
}

// Nobody knows what is in it, so nothing can be changed and it isn't written over.
TEST(a_file_that_cannot_be_read_stays) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta").end();
    const std::string before = psp.files.files.at(favouritesFile).data;
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path == favouritesFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.start();
    CHECK(psp.tile().empty());
    psp.open("PSP").to_page("Alpha");
    CHECK(label(psp.view(), Key::Select).empty());
    psp.press(Key::Select);
    CHECK(!psp.marked() && psp.files.files.at(favouritesFile).data == before);
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    CHECK(psp.again().open().names() == Strings({"Beta"}));
}

TEST(a_failed_write_is_tried_again) {
    Fav psp;
    psp.begin();
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == favouritesFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.mark("PSP", "Beta");
    CHECK(psp.view().message == "Favourites aren't saved yet.");
    CHECK(!psp.holds(favouritesFile) && psp.tile() == "1 game" && psp.view().bar == "Favourites aren't saved yet.");
    psp.pass(25);
    CHECK(psp.view().bar == "Favourites aren't saved yet.");
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.pass(25);
    CHECK(psp.view().bar.empty() && psp.holds(favouritesFile));
    CHECK(psp.again().open().names() == Strings({"Beta"}));
}

// Until the app closes. What was there before is whole.
TEST(a_write_that_never_works) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta");
    const std::string before = psp.files.files.at(favouritesFile).data;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == favouritesFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.mark("PSP", "Alpha");
    CHECK(psp.view().message == "Favourites aren't saved yet.");
    psp.home();
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    CHECK(psp.files.files.at(favouritesFile).data == before);
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.start();
    CHECK(psp.open().names() == Strings({"Beta"}) && psp.home().view().bar.empty());
}

// Wherever the memory runs out while it is saved, the change isn't taken for saved.
TEST(short_memory_while_saving) {
    int good = 0;
    for (bool failed = true; failed; ++good) {
        CHECK(good < 2000);
        Fav psp;
        psp.begin();
        psp.open("PSP").to_page("Beta");
        psp.app->key(Key::Select);
        {
            const ShortMemory memory(good);
            for (int i = 0; i < 3; ++i) {
                try {
                    psp.app->work(Worker::Jobs);
                } catch (const std::bad_alloc&) {
                    CHECK(!"it has to stay inside");
                }
            }
        }
        failed = ShortMemory::failed();
        psp.pass(12);
        rb::Favourites kept;
        kept.take(*rb::read_favourites(psp.files));
        CHECK(kept.ids(rb::server_mark(origin)).size() == 1);
    }
    CHECK(good > 5);
}

TEST(no_room_for_more) {
    Fav psp;
    rb::Favourites full;
    full.take("");
    for (int i = 0; i < static_cast<int>(rb::Favourites::most); ++i)
        full.add(rb::game_key(rb::server_mark(origin), 5000 + i), {.id = 5000 + i, .name = "Game " + std::to_string(i), .platformSlug = "psp", .cover = "", .files = {}});
    CHECK(rb::write_favourites(psp.files, *full.to_write()));
    psp.begin();
    CHECK(psp.tile() == "500 games");
    psp.open("PSP").to_page("Beta").press(Key::Select);
    CHECK(!psp.marked() && psp.view().message == "There is no room for more favourites. Take one away first.");
    CHECK(psp.tile() == "500 games");
    psp.open();
    const std::string first = psp.view().cells.at(0).name;
    psp.press(Key::Ok);
    psp.change();
    psp.press(Key::Back);
    CHECK(psp.view().cells.at(0).name != first);
    psp.mark("PSP", "Beta");
    CHECK(psp.view().message.empty() && psp.tile() == "500 games");
}

TEST(from_downloads) {
    Fav psp;
    psp.begin();
    psp.download_one("Beta").download();
    psp.again(false);
    while (psp.view().title != "Downloads" || psp.view().rows.empty()) psp.press(Key::PreviousTab);
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Beta");
    psp.change();
    CHECK(psp.open().names() == Strings({"Beta"}) && holds_text(psp.to_page("Beta").view(), "Play"));
    rb::Favourites kept;
    kept.take(*rb::read_favourites(psp.files));
    const std::string server = rb::server_mark(origin);
    CHECK(kept.ids(server).size() == 1 && !kept.rom(server, kept.ids(server)[0])->files.empty());
}

// The PSP slept meanwhile, and the other stick has this app too. What belongs to it isn't touched.
TEST(another_memory_stick) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Beta");
    const auto first = psp.files.files;
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    psp.put(favouritesFile, "its own");
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.settle();
    psp.mark("PSP", "Alpha");
    psp.pass(25);
    psp.end();
    CHECK(psp.files.files.at(favouritesFile).data == "its own");
    psp.files.files = first;
    psp.start();
    CHECK(psp.open().names() == Strings({"Beta"}));
}

TEST(sort_search_and_filter_of_the_list) {
    Fav psp;
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc"));
    psp.begin();
    psp.mark("PSP", "Beta").mark("PSP", "Alpha").mark("Super Nintendo", "Kid").mark("My games", "My disc");
    psp.open();
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Kid", "My disc"}));
    psp.press(Key::Search).type("BET");
    CHECK(psp.names() == Strings({"Beta"}));
    psp.home().open();
    psp.press(Key::Sort);
    CHECK(psp.view().detail == "Favourites" && !holds_text(psp.view(), "Favourites"));
    psp.go_to("Console").press(Key::Ok);
    CHECK(psp.row_texts() == Strings({"Any", "PlayStation Portable", "Super Nintendo"}));
    psp.go_to("Super Nintendo").press(Key::Ok).press(Key::Back);
    CHECK(psp.names() == Strings({"Kid"}) && psp.view().detail == "Super Nintendo: 1 game");
    // My games has its own.
    CHECK(psp.open("My games").names() == Strings({"My disc"}) && psp.view().detail == "1 game");
}

TEST(the_filter_of_my_games) {
    Fav psp;
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc"));
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    psp.put("ms0:/ISO/Beta.iso", an_iso("", 40'000));
    psp.begin();
    psp.mark("PSP", "Alpha").mark("PSP", "Gamma").mark("My games", "My disc");
    psp.open("My games");
    CHECK(psp.names() == Strings({"Alpha", "Beta", "My disc"}));
    psp.press(Key::Sort).go_to("Favourites").press({Key::Ok, Key::Back});
    CHECK(psp.names() == Strings({"Alpha", "My disc"}) && psp.view().detail == "Favourites: 2 games");
    // One that is taken away leaves the list.
    psp.to_page("Alpha").change();
    CHECK(psp.press(Key::Back).view().title == "My games" && psp.names() == Strings({"My disc"}));
    psp.press(Key::Sort).go_to("Clear filters").press({Key::Ok, Key::Back});
    CHECK(psp.names().size() == 3);
}

TEST(the_filter_of_a_library) {
    Fav psp;
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    psp.begin();
    psp.mark("PSP", "Alpha").mark("PSP", "Gamma").home();
    psp.open_platform("PSP");
    psp.press(Key::Sort).go_to("Favourites").press({Key::Ok, Key::Back});
    psp.settle();
    CHECK(psp.names() == Strings({"Alpha", "Gamma"}) && psp.view().detail == "Favourites: 2 games" && psp.view().bar.empty());
    // The server hasn't been asked for its own ones.
    CHECK(psp.site.count("favorite") == 0);
    psp.to_page("Gamma").change();
    psp.press(Key::Back);
    CHECK(psp.names() == Strings({"Alpha"}));
    psp.to_page("Alpha").change();
    psp.press(Key::Back);
    CHECK(psp.names().empty() && has(psp.view().message, "No game matches the filters"));
    psp.press(Key::Ok);
    psp.to_page("Alpha").change();
    psp.press(Key::Back);
    psp.to_page("Beta").change();
    psp.press(Key::Back).press(Key::Sort).go_to("Favourites").press(Key::Ok).go_to("On this PSP").press({Key::Ok, Key::Ok, Key::Back});
    psp.settle();
    CHECK(psp.names() == Strings({"Beta"}) && psp.view().detail == "Not on this PSP, Favourites: 1 game");
}

// The last one leaves the list between what the player saw and their press, which was meant for that game.
TEST(a_press_when_the_last_one_has_just_left) {
    Fav psp;
    psp.begin();
    psp.mark("PSP", "Alpha").home();
    psp.open_platform("PSP");
    psp.press(Key::Sort).go_to("Favourites").press({Key::Ok, Key::Back});
    psp.to_page("Alpha");
    psp.app->key(Key::Select);
    psp.app->key(Key::Back);
    CHECK(psp.names() == Strings({"Alpha"}));
    while (psp.app->work(Worker::Jobs)) {}
    psp.app->key(Key::Ok);
    CHECK(psp.names().empty() && has(psp.view().message, "No game matches the filters"));
    psp.press(Key::Ok);
    CHECK(psp.names().size() == 3);
}

TEST_MAIN
