// The index of the games on this PSP. All names are made up.
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../../core/source/my_games.hpp"
#include "rb/console.hpp"

#include <chrono>
#include <cstdio>

using rb::Game;
using rb::MyFilter;
using rb::MyGames;
using rb::MySort;
using Ids = std::vector<int>;

namespace {

const std::string home = "0123456789abcdef", other = "fedcba9876543210";

Game a_game(int id, const std::string& name, const std::string& slug = "snes") {
    Game game;
    game.rom = {.id = id, .name = name, .platformSlug = slug, .cover = "/assets/romm/resources/roms/2/" + std::to_string(id) + "/cover/small.png?ts=2026-01-02 03:04:05",
                .files = {{.id = id * 10, .name = name + ".sfc", .folder = "", .category = "game", .size = 1234, .updatedAt = "x", .sha1 = "y", .md5 = "z", .missing = false}}};
    game.rom.fsName = name + ".sfc";
    game.rom.consoleFolder = slug;
    game.rom.updatedAt = "2026";
    game.onThisPs3 = true;
    return game;
}
MyGames empty(const std::string& server = home) {
    MyGames games;
    games.begin(server);
    games.take("");
    return games;
}
MyGames read(MemoryFiles& files, const std::string& server = home) {
    MyGames games;
    games.begin(server);
    if (const auto content = rb::read_my_games(files, server)) games.take(*content);
    return games;
}
uint32_t never(int) { return 0; }
Ids order(const MyGames& games, MySort sort = MySort::Name, const MyFilter& filter = {}, std::string_view search = "") {
    return games.order(sort, filter, search, never).ids;
}

}  // namespace

TEST(all_that_a_page_needs_is_there_after_a_restart) {
    MemoryFiles files;
    MyGames games = empty();
    Game game = a_game(7, "\u00c7ilek", "psx");
    game.rom.files.push_back({.id = 71, .name = "EBOOT.PBP", .folder = "disc 2", .category = "", .size = 5'000'000'000, .updatedAt = "", .sha1 = "", .md5 = "", .missing = true});
    game.rom.files.back().discId = "ABCD12345";
    game.herePath = "ms0:/PSP/GAME/ABCD12345";
    game.hereBytes = 6'000'000'000;
    game.hereElsewhere = true;
    CHECK(games.put(game, "PlayStation") && games.changed());
    Game zip = a_game(3, "Alpha");
    zip.onThisPs3 = false;
    zip.hereAsZip = zip.zipDiffers = true;
    CHECK(games.put(zip, "Super Nintendo"));
    CHECK(rb::write_my_games(files, home, games.to_write()));

    const MyGames after = read(files);
    CHECK(after.known() && !after.changed() && after.size() == 2 && after.has(3) && !after.has(4));
    const Game found = *after.game(7);
    CHECK(found.rom.name == "\u00c7ilek" && found.rom.platformSlug == "psx" && found.rom.console == "PlayStation" && found.rom.consoleFolder == "psx");
    CHECK(found.rom.cover == game.rom.cover && found.rom.fsName == game.rom.fsName && found.rom.files.size() == 2);
    CHECK(found.rom.files[0].name == "\u00c7ilek.sfc" && found.rom.files[0].size == 1234 && found.rom.files[0].category == "game" && !found.rom.files[0].missing);
    CHECK(found.rom.files[1].id == 71 && found.rom.files[1].name == "EBOOT.PBP" && found.rom.files[1].folder == "disc 2" && found.rom.files[1].missing);
    CHECK(found.rom.files[1].size == 5'000'000'000 && found.rom.files[1].discId == "ABCD12345");
    CHECK(found.onThisPs3 && found.herePath == "ms0:/PSP/GAME/ABCD12345" && found.hereBytes == 6'000'000'000 && found.hereElsewhere && !found.hereAsZip);
    const Game foundZip = *after.game(3);
    CHECK(!foundZip.onThisPs3 && foundZip.hereAsZip && foundZip.zipDiffers && foundZip.is_here() && !foundZip.hereElsewhere);
}

TEST(two_servers_never_mix) {
    MemoryFiles files;
    MyGames games = empty();
    games.put(a_game(1, "Alpha"), "Super Nintendo");
    CHECK(rb::write_my_games(files, home, games.to_write()));
    CHECK(read(files, other).known() && read(files, other).size() == 0);
    games.begin(other);
    CHECK(!games.known() && games.size() == 0 && games.server() == other && !games.changed());
    CHECK(read(files).size() == 1);
}

TEST(a_damaged_index_counts_as_none) {
    MemoryFiles files;
    MyGames games = empty();
    for (int id = 1; id < 4; ++id) games.put(a_game(id, "Alpha " + std::to_string(id)), "Super Nintendo");
    games.set_mark(2, "snes", 77);
    const std::string content = games.to_write();
    MyGames other = games;
    other.written(true);
    other.forget_marks();
    CHECK(games.mark_of(2) == 77 && other.mark_of(2) == 0 && other.changed());
    CHECK(rb::write_my_games(files, home, content));
    const std::string path = rb::data_folder() + "/my-games-" + home + ".dat", good = files.files.at(path).data;
    for (size_t at = 0; at < good.size(); ++at) {
        files.files.at(path).data = good;
        files.files.at(path).data[at] ^= 4;
        CHECK(read(files).known() && read(files).size() == 0);
    }
    // Also what has a right sum but isn't one.
    for (size_t size = 0; size < content.size(); ++size) {
        MyGames cut = empty();
        cut.take(std::string_view(content).substr(0, size));
        CHECK(cut.known() && cut.size() == 0 && cut.mark_of(2) == 0);
    }
    for (size_t at = 0; at < content.size(); ++at) {
        std::string damaged = content;
        damaged[at] ^= 0x41;
        MyGames wrong = empty();
        wrong.take(damaged);
        for (const int id : order(wrong)) wrong.game(id);
    }
    files.files.at(path).data = good;
    files.failAt = files.calls + 1;
    CHECK(!read(files).known());
}

TEST(no_server_address_in_the_index) {
    const std::string kept = "/assets/7.png?ts=2026-01-02 03:04:05";
    MyGames games = empty();
    Game game = a_game(7, "Alpha");
    game.rom.cover = "https://romm.example" + kept;
    games.put(game, "Super Nintendo");
    CHECK(!games.to_write().contains("romm.example") && games.game(7)->rom.cover.empty());
    game.rom.cover = kept + "&token=secret";
    games.put(game, "Super Nintendo");
    CHECK(!games.to_write().contains("secret") && games.game(7)->rom.cover == kept);
    // From the version before. Its place in the file has the same length.
    game.rom.cover = "/assets/romm/covers/7.png";
    games.put(game, "Super Nintendo");
    std::string old = games.to_write();
    old.replace(old.find(game.rom.cover), game.rom.cover.size(), "https://romm.example/7.png", game.rom.cover.size());
    MyGames after = empty();
    after.take(old);
    CHECK(after.size() == 1 && after.game(7)->rom.name == "Alpha" && after.game(7)->rom.cover.empty() && after.changed() && !after.to_write().contains("romm.example"));
}

TEST(what_is_known_changes_nothing) {
    MyGames games = empty();
    CHECK(games.put(a_game(1, "Alpha"), "Super Nintendo"));
    games.written(true);
    CHECK(!games.put(a_game(1, "Alpha"), "Super Nintendo") && !games.drop(2) && !games.changed());
    // The queue knows less of it after a restart.
    Game less = a_game(1, "Alpha");
    less.rom.cover.clear();
    less.rom.fsName.clear();
    less.rom.consoleFolder.clear();
    CHECK(!games.put(less, "Super Nintendo") && !games.changed());
    Game renamed = a_game(1, "Alpha 2");
    CHECK(games.put(renamed, "Super Nintendo") && games.changed() && games.size() == 1 && games.game(1)->rom.name == "Alpha 2");
    CHECK(games.drop(1) && games.size() == 0);
    games.written(false);
    CHECK(games.changed());
}

TEST(the_orders) {
    MyGames games = empty();
    games.put(a_game(1, "beta"), "Super Nintendo");
    games.put(a_game(2, "Alpha"), "Super Nintendo");
    games.put(a_game(3, "Gamma", "gba"), "Game Boy Advance");
    games.put(a_game(4, "9 Lives", "gba"), "Game Boy Advance");
    games.put(a_game(5, "\u00c9chos", "psp"), "PlayStation Portable");
    CHECK(order(games) == Ids({4, 2, 1, 3, 5}));
    CHECK(order(games, MySort::Console) == Ids({4, 3, 5, 2, 1}));
    const auto played = [](int id) -> uint32_t { return id == 3 ? 7 : id == 1 ? 9 : 0; };
    CHECK(games.order(MySort::Played, {}, "", played).ids == Ids({1, 3, 4, 2, 5}));
    const std::vector<rb::Letter> letters = games.order(MySort::Name, {}, "", never).letters;
    CHECK(letters == std::vector<rb::Letter>({{'#', 0}, {'A', 1}, {'B', 2}, {'G', 3}}));
    CHECK(games.order(MySort::Played, {}, "", played).letters.empty());
}

TEST(filter_and_search) {
    MyGames games = empty();
    games.put(a_game(1, "Copper Bakery"), "Super Nintendo");
    games.put(a_game(2, "Copper Kid", "gba"), "Game Boy Advance");
    games.put(a_game(3, "Silver Bakery", "gba"), "Game Boy Advance");
    CHECK(games.consoles() == std::vector<std::string>({"Game Boy Advance", "Super Nintendo"}));
    CHECK(order(games, MySort::Name, {.console = "Game Boy Advance"}) == Ids({2, 3}));
    CHECK(order(games, MySort::Name, {}, "COPPER") == Ids({1, 2}) && order(games, MySort::Name, {}, "bak cop") == Ids({1}));
    CHECK(order(games, MySort::Name, {.console = "Game Boy Advance"}, "bakery") == Ids({3}) && order(games, MySort::Name, {}, "x").empty());
    games.drop(1);
    CHECK(games.consoles() == std::vector<std::string>({"Game Boy Advance"}));
}

TEST(each_is_looked_at_once_console_by_console) {
    MyGames games = empty();
    games.put(a_game(1, "A"), "Super Nintendo");
    games.put(a_game(2, "B", "gba"), "Game Boy Advance");
    games.put(a_game(3, "C"), "Super Nintendo");
    CHECK(games.to_look_at(10) == Ids({1, 3}) && games.to_look_at(1) == Ids({1}));
    games.looked_at({1, 3, 99});
    CHECK(games.to_look_at(10) == Ids({2}));
    games.looked_at({2});
    CHECK(games.to_look_at(10).empty());
    games.look_again();
    CHECK(games.to_look_at(10) == Ids({1, 3}));
}

TEST(a_game_with_very_many_files_is_left_out) {
    MyGames games = empty();
    Game game = a_game(1, "Alpha");
    games.put(game, "Super Nintendo");
    for (int i = 0; i < 2000; ++i) game.rom.files.push_back({.id = i, .name = "file " + std::to_string(i), .folder = "x", .category = "", .size = 1, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false});
    CHECK(games.put(game, "Super Nintendo") && games.size() == 0);
}

// A mark says that all games of its list are here.
TEST(a_game_that_goes_takes_its_consoles_mark_along) {
    MemoryFiles files;
    MyGames games = empty();
    games.put(a_game(1, "Alpha"), "Super Nintendo");
    games.put(a_game(2, "Beta", "psp"), "PSP");
    games.set_mark(5, "snes", 77);
    games.set_mark(6, "psp", 78);
    CHECK(rb::write_my_games(files, home, games.to_write()));
    MyGames after = read(files);
    CHECK(after.mark_of(5) == 77 && after.mark_of(6) == 78);
    CHECK(!after.drop(3) && after.mark_of(5) == 77);
    CHECK(after.drop(1) && after.mark_of(5) == 0 && after.mark_of(6) == 78 && after.has(2) && after.size() == 1);
}

// Otherwise the next start would call the file damaged.
TEST(the_file_is_never_too_large_to_be_read) {
    MemoryFiles files;
    MyGames games = empty();
    for (int id = 1; id <= 200; ++id) {
        Game game = a_game(id, "Alpha " + std::to_string(id));
        for (int file = 0; file < 300; ++file)
            game.rom.files.push_back({.id = 1000 + file, .name = "A file with quite a long name, " + std::to_string(10'000 + file), .folder = "disc", .category = "game", .size = 1, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false});
        games.put(game, "Super Nintendo");
    }
    const std::string content = games.to_write();
    CHECK(games.size() > 100 && games.size() < 200 && content.size() < MyGames::mostBytes + 1000);
    CHECK(rb::write_my_games(files, home, content) && read(files).size() == games.size());
    // The room of one that goes is free again, also after a restart.
    MyGames after = read(files);
    CHECK(!after.put(a_game(500, std::string(30'000, 'n')), "Super Nintendo"));
    CHECK(after.drop(1) && after.put(a_game(500, "Small"), "Super Nintendo"));
    CHECK(!rb::write_my_games(files, other, std::string((4 << 20) + 1, 'x')) && files.files.size() == 1);
}

TEST(a_thousand_games_are_small) {
    MemoryFiles files;
    MyGames games = empty();
    for (int id = 1; id <= 1000; ++id) games.put(a_game(id, "A game with a usual name " + std::to_string(id), id % 3 ? "snes" : "gba"), id % 3 ? "Super Nintendo" : "Game Boy Advance");
    CHECK(rb::write_my_games(files, home, games.to_write()));
    const size_t onDrive = files.files.at(rb::data_folder() + "/my-games-" + home + ".dat").data.size();
    const auto start = std::chrono::steady_clock::now();
    const MyGames after = read(files);
    const auto readIn = std::chrono::steady_clock::now();
    CHECK(after.order(MySort::Played, {}, "", never).ids.size() == 1000);
    const auto done = std::chrono::steady_clock::now();
    const auto us = [](auto time) { return static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(time).count()); };
    std::printf("  1000 games: %zu bytes on the drive, %zu in memory; read in %lld us, ordered in %lld us\n", onDrive, after.bytes(), us(readIn - start), us(done - readIn));
    CHECK(after.size() == 1000 && onDrive < 300'000 && after.bytes() < 350'000);
}

TEST_MAIN
