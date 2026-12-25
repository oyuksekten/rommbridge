// Consoles and games on the memory stick, in the whole app: what shows without the server, and what changes when it answers.
#include "app_tools_psp.hpp"
#include "short_memory.hpp"

namespace {

const std::string lists = data + "/lists/";
const std::string noAnswer = "Saved list. The server doesn't answer.";

// 60 PSP games, of which the screen shows 6. The names are in the order of the ids.
struct Shelves : Psp {
    explicit Shelves(int games = 60) {
        packCover = [](const std::string& file, bool&) { return "packed " + file; };
        site.games.clear();
        for (int i = 0; i < games; ++i) {
            add("Game " + std::to_string(1000 + i), 1000);
            site.games.back().changed = "2026-01-02T03:" + std::to_string(10 + i / 40) + ":" + std::to_string(10 + i % 40) + "+00:00";
        }
        add("Other", 1000, "snes", ".sfc");
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":60},
            {"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
    }
    Shelves& restart() {
        start();
        return *this;
    }
    // As the player does it, once the server is there or not.
    Shelves& visit() {
        restart().open_library();
        return *this;
    }
    void go_offline() { site.nets[origin] = rb::Net::Offline; }
    void go_online() {
        site.nets.clear();
        app->network_back();
        settle();
    }
    std::string name() const {
        const View now = view();
        return now.cursor < 0 ? "" : now.cells.at(static_cast<size_t>(now.cursor)).name;
    }
    size_t saved() const {
        return static_cast<size_t>(std::ranges::count_if(files.files, [](const auto& file) { return file.first.starts_with(lists); }));
    }
    // Only the server's: the PSP can't know it.
    void change(int id, const std::string& newName) {
        ++changes;
        for (Game& game : site.games)
            if (game.id == id) game.name = newName, game.changed = "2026-02-0" + std::to_string(changes) + "T00:00:00+00:00";
        std::ranges::stable_sort(site.games, {}, &Game::name);
    }
    int changes = 0;
    Shelves& down(int rows) {
        for (int i = 0; i < rows; ++i) press(Key::Down);
        return *this;
    }
    // One step of a worker after the other, until the server was asked for this.
    void until(const std::string& part) {
        const int before = site.count(part);
        for (int i = 0; i < 1000 && site.count(part) == before; ++i) app->work(Worker::Jobs) || app->work(Worker::Covers);
        CHECK(site.count(part) == before + 1);
    }
};

const std::string orders = "with_rom_id_index=true", byIds = "&rom_ids=", newer = "&updated_after=";

}  // namespace

// ---- Without the server

TEST(the_copy_shows_without_the_server) {
    Shelves psp;
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.view().bar.empty());
    psp.go_offline();
    psp.restart();
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.size() == 2 && psp.view().bar == noAnswer);
    psp.open_library();
    CHECK(psp.name() == "Game 1000" && psp.view().total == 60 && psp.view().bar == noAnswer && psp.view().message.empty());
    // A game that was never loaded.
    psp.down(55);
    CHECK(has(psp.view().message, "This game isn't saved."));
    psp.go_online();
    CHECK(!psp.name().empty() && psp.name() != "Game 1000" && psp.view().bar.empty() && psp.view().message.empty());
    psp.press({Key::Back});
    CHECK(psp.view().kind == Kind::Home && psp.view().bar.empty());
}

// Before the first answer, not only after it has failed.
TEST(the_copy_does_not_wait_for_the_server) {
    Shelves psp;
    psp.visit();
    const size_t before = psp.site.asked.size();
    psp.make();
    bool seen = false;
    psp.app->tick();
    const auto net = [&] { return psp.site.asked.size() - before; };
    while (net() == 0 && psp.app->work(Worker::Jobs)) seen = seen || (psp.view().kind == Kind::Home && !psp.view().tiles.empty());
    CHECK(seen && psp.view().tiles.size() == 2);
    psp.settle();
    const size_t opened = psp.site.asked.size();
    psp.app->key(Key::Ok);
    while (psp.site.asked.size() == opened && psp.app->work(Worker::Jobs))
        if (psp.site.asked.size() == opened && !psp.view().cells.empty() && psp.name() == "Game 1000") seen = false;
    CHECK(!seen);  // the first games were there before the first question
}

TEST(the_covers_thread_reads_the_copy_while_the_server_is_silent) {
    Shelves psp;
    psp.visit();
    psp.make();
    psp.app->tick();
    psp.app->work(Worker::Jobs);
    CHECK(psp.view().kind == Kind::Home);
    bool shown = false;
    const auto look = [&] {
        psp.app->key(Key::Ok);
        for (int i = 0; i < 20; ++i) psp.app->work(Worker::Covers);
        shown = psp.view().kind == Kind::Library && psp.name() == "Game 1000";
    };
    psp.site.afterPage = [&] {};
    std::atomic<bool> over = false;
    {
        const std::lock_guard lock(psp.site.mutex);
        psp.site.hold = true;
    }
    std::thread jobs([&] {
        while (!over)
            if (!psp.app->work(Worker::Jobs)) std::this_thread::yield();
    });
    {
        std::unique_lock lock(psp.site.mutex);
        CHECK(psp.site.changed.wait_for(lock, std::chrono::seconds(5), [&] { return psp.site.held == 1; }));
    }
    look();
    CHECK(shown);
    {
        const std::lock_guard lock(psp.site.mutex);
        psp.site.hold = false;
        psp.site.changed.notify_all();
    }
    over = true;
    jobs.join();
}

TEST(another_order_without_the_server) {
    Shelves psp;
    psp.visit();
    psp.go_offline();
    psp.visit();
    psp.press(Key::Sort).go_to("Largest").press(Key::Ok);
    CHECK(psp.view().kind != Kind::Rows && has(psp.view().message, "This order isn't saved.") && !psp.view().waiting);
    psp.go_online();
    CHECK(psp.view().total == 60 && !psp.name().empty() && psp.view().message.empty());
    // Now it is.
    psp.go_offline();
    psp.visit();
    CHECK(psp.view().total == 60 && !psp.name().empty() && psp.view().bar == noAnswer);
}

TEST(a_search_is_neither_saved_nor_read_from_the_copy) {
    Shelves psp;
    psp.visit();
    const size_t before = psp.saved();
    const auto search = [&](const std::string& text) {
        psp.press(Key::Search);
        if (psp.view().keyboard) psp.type(text);
    };
    search("1007");
    CHECK(psp.saved() == before && psp.view().total == 1 && psp.name() == "Game 1007");
    psp.go_offline();
    psp.visit();
    search("1003");
    CHECK(psp.view().cells.empty() || psp.name().empty());
    CHECK(!psp.view().message.empty());
}

// ---- What has changed

TEST(the_same_list_again_shows_no_line_and_does_not_jump) {
    Shelves psp;
    psp.visit();
    psp.down(3);
    psp.restart().open_library();
    psp.make();
    psp.settle();
    psp.open_library();
    psp.down(2);
    const View before = psp.view();
    const int asked = psp.site.count("/api/roms?");
    psp.app->network_back();
    for (int i = 0; i < 50; ++i) {
        psp.app->work(Worker::Jobs);
        CHECK(psp.view() == before);
    }
    CHECK(psp.site.count("/api/roms?") == asked + 2);  // the order, and what was changed: nothing
}

TEST(a_changed_game_shows_its_new_name) {
    Shelves psp;
    psp.visit();
    psp.change(11, "Game 1000b");
    const int ids = psp.site.count(byIds), after = psp.site.count(newer);
    psp.visit();
    CHECK(psp.name() == "Game 1000b" && psp.site.count(byIds) == ids && psp.site.count(newer) == after + 1);
    psp.go_offline();
    psp.visit();
    CHECK(psp.name() == "Game 1000b");
}

TEST(the_cursor_stays_on_its_game_when_the_order_changes) {
    Shelves psp;
    psp.visit();
    psp.down(2);
    const std::string game = psp.name();
    const int place = psp.view().first + psp.view().cursor;
    psp.add("Game 0999", 1000);
    std::ranges::stable_sort(psp.site.games, {}, &Game::name);
    std::erase_if(psp.site.games, [](const Game& one) { return one.name == "Game 1050"; });
    psp.app->network_back();
    psp.settle();
    CHECK(psp.name() == game && psp.view().first + psp.view().cursor == place + 1 && psp.view().total == 60);
    // The game itself is gone: the same place, and a key that was meant for it does nothing.
    std::erase_if(psp.site.games, [&](const Game& one) { return one.name == game; });
    for (const Key key : {Key::Ok, Key::Select}) {
        psp.app->network_back();
        const std::string now = psp.name();
        const View seen = psp.view();
        (void)seen;
        std::erase_if(psp.site.games, [&](const Game& one) { return one.name == now; });
        while (psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers)) {}
        psp.app->key(key);  // before the new list was drawn
        psp.settle();
        CHECK(psp.view().kind == Kind::Library && psp.name() != now && psp.view().bar.empty());
        for (const Cell& cell : psp.view().cells) CHECK(!cell.selected);
    }
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Game);
}

TEST(selected_games_stay_selected_by_their_ids) {
    Shelves psp;
    psp.visit();
    psp.select({"Game 1001", "Game 1003"});
    psp.add("Game 0999", 1000);
    std::ranges::stable_sort(psp.site.games, {}, &Game::name);
    psp.app->network_back();
    psp.settle();
    const auto selected = [&] {
        std::string names;
        psp.to_game("Game 0999");
        for (const Cell& cell : psp.view().cells)
            if (cell.selected) names += cell.name + ",";
        return names;
    };
    CHECK(selected() == "Game 1001,Game 1003,");
}

// What isn't the whole order says nothing about which games are gone.
TEST(a_bad_answer_never_empties_the_list) {
    const std::string some = R"({"items":[],"total":60,"char_index":{},"rom_id_index":[11,12,13]})";
    const std::string twice = R"({"items":[],"total":3,"char_index":{},"rom_id_index":[11,12,12]})";
    const std::string cut = R"({"items":[],"total":3,"char_index":{},"rom_id_index":[11,12,)";
    for (const rb::Reply& bad : {rb::Reply{200, some}, rb::Reply{200, twice}, rb::Reply{200, cut}, rb::Reply{200, ""}, rb::Reply{200, "<html></html>"},
                                 rb::Reply{502, "<html></html>"}, rb::Reply{200, "[]"}}) {
        Shelves psp;
        psp.visit();
        const MemoryFiles before = psp.files;
        psp.site.replies[orders] = bad;
        psp.visit();
        CHECK(psp.view().total == 60 && psp.name() == "Game 1000" && psp.view().bar.starts_with("Saved list. "));
        for (const auto& [path, file] : before.files)
            if (path.starts_with(lists)) CHECK(psp.files.files.contains(path) && psp.files.files[path].data == file.data);
        psp.site.replies.clear();
        psp.app->network_back();
        psp.settle();
        CHECK(psp.view().bar.empty() && psp.view().total == 60);
    }
}

TEST(a_console_that_is_empty_now) {
    Shelves psp;
    psp.visit();
    std::erase_if(psp.site.games, [](const Game& game) { return game.slug == "psp"; });
    psp.visit();
    CHECK(psp.view().total == 0 && psp.view().cells.empty() && !psp.view().message.empty());
}

TEST(many_changes_are_not_loaded_at_once) {
    Shelves psp(230);
    psp.visit();
    for (int round = 0; round < 9; ++round) psp.press(Key::NextLetter), psp.down(12);
    for (Game& game : psp.site.games) game.changed = "2026-03-01T00:00:00+00:00", game.name += "x";
    const int ids = psp.site.count(byIds), after = psp.site.count(newer);
    psp.visit();
    CHECK(psp.name() == "Game 1000x");
    CHECK(psp.site.count(newer) == after + 1 && psp.site.count(byIds) > ids && psp.site.count(byIds) <= ids + 3);
    // Each of them only once.
    const int now = psp.site.count(byIds);
    psp.down(3).pass(20);
    CHECK(psp.site.count(byIds) == now);
}

// ---- The console list

TEST(another_choice_of_consoles_on_the_server) {
    Shelves psp;
    psp.restart().go_to_tile("Super Nintendo");
    psp.site.platforms = R"([{"id":3,"slug":"gb","name":"Game Boy","rom_count":5},{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":60},
        {"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
    psp.make();
    psp.app->tick();
    // The new ones are here, and aren't shown yet.
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "write_atomic" || !path.ends_with("/consoles")) return;
        CHECK(psp.view().tiles.size() == 2 && psp.view().cursor == 0);
        psp.app->key(Key::Right);
    };
    psp.settle();
    CHECK(psp.view().tiles.size() == 3 && psp.view().tiles.at(static_cast<size_t>(psp.view().cursor)).name == "Super Nintendo");
}

// Nobody says that it is back: the Wi-Fi was there all the time.
TEST(a_server_that_is_back_is_noticed_with_the_next_list) {
    Shelves psp;
    psp.visit();
    psp.go_offline();
    psp.restart();
    CHECK(psp.view().bar == noAnswer);
    psp.site.nets.clear();
    const int asked = psp.site.count("/api/platforms");
    psp.open_library();
    CHECK(psp.view().bar.empty() && psp.site.count("/api/platforms") == asked + 1);
    psp.press(Key::Back);
    CHECK(psp.view().bar.empty() && psp.view().tiles.size() == 2);
}

TEST(icons_are_saved) {
    Shelves psp;
    psp.site.icon = [](const std::string& url) { return has(url, "snes") ? rb::Reply{404, ""} : rb::Reply{200, "icon of " + url}; };
    psp.restart();
    const int asked = psp.site.count("/assets/platforms/");
    CHECK(asked > 0);
    for (int i = 0; i < 2; ++i) psp.restart();
    CHECK(psp.site.count("/assets/platforms/") == asked);
}

// ---- Downloads

TEST(a_download_asks_for_the_size_first) {
    Shelves psp;
    psp.visit();
    for (Game& game : psp.site.games)
        if (game.id == 11) game.files[0].size = 5000;  // and its updated_at is as before
    psp.serve();
    psp.visit();
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Game);
    const int ids = psp.site.count(byIds);
    psp.press(Key::Ok).pass(1);
    CHECK(psp.site.count(byIds) == ids + 1);
    psp.download().download();
    CHECK(psp.holds("ms0:/ISO/Game 1000.iso") && psp.files.files["ms0:/ISO/Game 1000.iso"].data.size() == 5000);
}

TEST(a_download_without_the_server_starts_nothing) {
    Shelves psp;
    psp.visit();
    psp.go_offline();
    psp.visit();
    psp.press({Key::Ok, Key::Ok});
    CHECK(psp.view().kind == Kind::Game && !psp.view().message.empty() && !psp.view().working);
    psp.site.nets.clear();
    std::erase_if(psp.site.games, [](const Game& game) { return game.id == 11; });
    psp.press(Key::Ok);
    CHECK(psp.view().message == "This game is no longer on the server." && !psp.view().working);
}

// ---- What is written

TEST(nothing_is_written_or_asked_while_idle) {
    Shelves psp;
    psp.visit();
    psp.visit();
    int writes = 0;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (has(path, "/lists") && call != "read" && call != "size" && call != "exists") ++writes;
    };
    const size_t asked = psp.site.asked.size();
    psp.pass(600);
    CHECK(writes == 0 && psp.site.asked.size() == asked);
    // Nor when the server says what is there already.
    psp.visit();
    CHECK(psp.site.asked.size() > asked);
    std::string changed;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (has(path, "/lists") && (call == "append" || call == "write_atomic" || call == "remove" || call == "append_at")) changed += path + " ";
    };
    psp.visit();
    CHECK(changed.empty());
}

TEST(off_saves_no_list_and_shows_what_is_saved) {
    Shelves psp;
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Save lists and covers").press(Key::Ok);
    const size_t home = psp.saved();
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.saved() == home);
    psp.to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Save lists and covers").press(Key::Ok);
    psp.visit();
    CHECK(psp.saved() > home);
    psp.to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Save lists and covers").press(Key::Ok);
    psp.go_offline();
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.view().bar == noAnswer);
}

TEST(no_room_for_lists) {
    Shelves psp;
    psp.files.space = rb::spareBytes;
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.saved() == 0);
    psp.down(20);
    CHECK(!psp.name().empty());
}

TEST(disconnecting_deletes_the_lists_and_no_file_names_the_server) {
    Shelves psp;
    psp.visit();
    CHECK(psp.saved() > 2);
    for (const auto& [path, file] : psp.files.files) {
        if (!path.starts_with(lists)) continue;
        CHECK(!has(path, "example") && !has(file.data, origin) && !has(file.data, oldToken) && !has(file.data, "example"));
    }
    psp.to_tab("Settings").go_to("Disconnect").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.view().title == "Your RomM server" && psp.saved() == 0);
}

TEST(sleep_waits_for_a_list_that_is_being_written) {
    Shelves psp;
    psp.restart();
    bool seen = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "append" || !has(path, "/lists/") || std::exchange(seen, true)) return;
        psp.app->hold("Going to sleep.");
        CHECK(!psp.app->holding());
    };
    psp.open_library();
    CHECK(seen && psp.app->holding() && psp.name() == "Game 1000");
    psp.files.before = [&](std::string_view call, const std::string& path) { CHECK(!has(path, "/lists/") || (call != "append" && call != "write_atomic")); };
    psp.down(20);
    CHECK(!psp.name().empty());
}

TEST(a_damaged_copy_is_loaded_again) {
    Shelves psp;
    psp.visit();
    for (auto& [path, file] : psp.files.files)
        if (path.starts_with(lists) && !file.data.empty()) file.data[file.data.size() / 2] ^= 0x55;
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.view().total == 60 && psp.view().bar.empty());
    psp.go_offline();
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.view().total == 60);
}

// ---- Other servers

TEST(a_romm_without_the_order_is_asked_page_by_page) {
    Shelves psp;
    psp.site.idIndex = false;
    psp.visit();
    CHECK(psp.name() == "Game 1000" && psp.view().total == 60 && psp.view().bar.empty() && psp.view().message.empty());
    psp.down(20);
    CHECK(!psp.name().empty());
    const int asked = psp.site.count(orders);
    psp.press(Key::Back).press(Key::Ok);
    CHECK(psp.name() == "Game 1000" && psp.site.count(orders) == asked);  // it isn't asked again
}

TEST(a_sign_in_that_was_refused) {
    Shelves psp;
    psp.visit();
    const size_t before = psp.saved();
    psp.site.replies["/api/roms?"] = {401, R"({"detail":"no"})"};
    psp.app->network_back();
    psp.settle();
    CHECK(psp.saved() == before && psp.view().kind != Kind::Library);
}

// ---- The whole library

TEST(the_whole_library_works_without_the_server) {
    Shelves psp;
    psp.site.coverTime = "1";
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Store the whole").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(row(psp.view(), "Store the whole").detail == "Done");
    CHECK(psp.site.count(orders) == 12);
    psp.go_offline();
    psp.visit();
    for (int i = 0; i < 6; ++i) {
        psp.press(Key::Sort);
        for (int k = 0; k < 6; ++k) psp.press(Key::Up);
        for (int k = 0; k < i; ++k) psp.press(Key::Down);
        psp.press(Key::Ok);
        CHECK(psp.view().total == 60 && !psp.name().empty() && psp.view().bar == noAnswer);
        psp.down(15);
        CHECK(!psp.name().empty() && !psp.app->cover(psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).cover).empty());
    }
    // Another run finds nothing to load.
    psp.site.nets.clear();
    const int ids = psp.site.count(byIds), pictures = psp.site.count("/cover/small");
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Store the whole").press(Key::Ok);
    CHECK(!psp.view().asks && has(psp.view().message, "stored already"));
    CHECK(psp.site.count(byIds) == ids && psp.site.count("/cover/small") == pictures);
}

TEST(a_romm_without_the_order_stores_the_covers) {
    Shelves psp;
    psp.site.coverTime = "1";
    psp.site.idIndex = false;
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Store the whole").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(row(psp.view(), "Store the whole").detail == "Done" && psp.site.count("/cover/small") == 61);
    psp.press(Key::Ok);
    CHECK(!psp.view().asks && has(psp.view().message, "stored already"));
}

// What was changed on the server, or is new or gone, is all that the next run loads.
TEST(another_run_brings_only_what_is_new) {
    Shelves psp;
    psp.site.coverTime = "1";
    const auto store = [&] {
        psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Store the whole").press({Key::Ok, Key::Right, Key::Ok});
    };
    store();
    psp.add("Game 2000", 1000);
    psp.change(11, "Game 1000b");
    const int ids = psp.site.count(byIds), pictures = psp.site.count("/cover/small");
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":61},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
    store();
    CHECK(row(psp.view(), "Store the whole").detail == "Done");
    CHECK(psp.site.count(byIds) == ids + 1 && psp.site.count("/cover/small") == pictures + 1);
    psp.go_offline();
    psp.visit();
    CHECK(psp.view().total == 61 && psp.name() == "Game 1000b");
    psp.to_game("Game 1000b");
}

// ---- Memory and threads

TEST(a_list_that_is_short_of_memory) {
    for (int good = 0, failed = 1; failed; good += 1 + good / 12) {
        Shelves psp;
        psp.visit();
        psp.change(12, "Game 1001b");
        psp.add("Game 0999", 1000);
        std::ranges::stable_sort(psp.site.games, {}, &Game::name);
        psp.restart();
        psp.app->key(Key::Ok);
        {
            const ShortMemory memory(good, 2000);
            for (int i = 0; i < 60; ++i) {
                psp.app->work(Worker::Jobs);
                psp.app->work(Worker::Covers);
            }
            failed = ShortMemory::failed();
        }
        psp.app->network_back();
        psp.settle();
        psp.visit();
        CHECK(psp.view().total == 61 && psp.view().bar.empty());
        psp.to_game("Game 1001b");
        CHECK(psp.name() == "Game 1001b");
    }
}

TEST(all_threads_with_lists) {
    Shelves psp(200);
    psp.site.coverTime = "1";
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Store the whole").press(Key::Ok);
    std::atomic<bool> over = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!psp.app->work(worker)) std::this_thread::yield();
        });
    for (const Key key : {Key::Right, Key::Ok, Key::Back, Key::Back}) psp.app->key(key);
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    for (int i = 0; i < 400 || !psp.app->should_sleep(); ++i) {
        ++psp.clock;
        psp.app->tick();
        const View now = psp.view();
        if (now.kind == Kind::Home) psp.app->key(Key::Ok);
        else if (i % 40 == 39) psp.app->key(Key::Back);
        else if (i % 3 == 0) psp.app->key(Key::Down);
        if (i % 50 == 0) psp.app->network_back();
        if (std::chrono::steady_clock::now() > give_up) {
            CHECK(!"it took too long");
            break;
        }
        std::this_thread::yield();
    }
    psp.app->stop();
    over = true;
    for (std::thread& thread : threads) thread.join();
    psp.go_offline();
    psp.visit();
    CHECK(psp.view().total == 200 && psp.name() == "Game 1000");
}

TEST_MAIN
