// What was played: the order of the starts, and its file.
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../../core/source/played.hpp"
#include "rb/console.hpp"

using rb::Played;
using rb::PlayedGames;

namespace {

const std::string path = rb::data_folder() + "/played.dat";

std::string order(const PlayedGames& games) {
    std::string text;
    for (const Played& one : games.games()) text += (text.empty() ? "" : " ") + one.game;
    return text;
}
bool save(PlayedGames& games, MemoryFiles& files) {
    const auto content = games.to_write();
    if (!content || !rb::write_played(files, *content)) return false;
    games.written(games.version());
    return true;
}
PlayedGames read(MemoryFiles& files) {
    PlayedGames games;
    if (const auto content = rb::read_played(files)) games.take(*content);
    return games;
}

}  // namespace

TEST(the_last_one_is_first_whatever_the_clock_says) {
    PlayedGames games;
    games.take("");
    games.started({.game = "a", .when = 5000});
    games.started({.game = "b", .when = 10});  // the clock was set back
    games.started({.game = "c", .when = 0});
    CHECK(order(games) == "c b a");
    games.started({.game = "a", .when = 3});
    CHECK(order(games) == "a c b" && games.of("a")->times == 2 && games.of("a")->when == 3);
    CHECK(games.turn_of("a") > games.turn_of("c") && games.turn_of("c") > games.turn_of("b") && games.turn_of("x") == 0);
}

TEST(it_is_there_after_a_restart) {
    MemoryFiles files;
    PlayedGames games = read(files);
    CHECK(games.known() && games.games().empty() && !games.to_write());
    games.started({.game = rb::game_key("0123456789abcdef", 7), .when = 1234, .file = "ms0:/ISO/\u00c7a.iso", .program = "gpsp"});
    CHECK(save(games, files) && !games.changed());
    const PlayedGames after = read(files);
    CHECK(after.games() == games.games() && after.of("0123456789abcdef:7")->program == "gpsp");
}

TEST(a_damaged_file_counts_as_none) {
    MemoryFiles files;
    PlayedGames games = read(files);
    games.started({.game = "a"});
    CHECK(save(games, files));
    const std::string good = files.files.at(path).data;
    for (size_t at = 0; at < good.size(); ++at) {
        files.files.at(path).data = good;
        files.files.at(path).data[at] ^= 1;
        CHECK(read(files).games().empty());
        files.files.at(path).data = good.substr(0, at);
        CHECK(read(files).games().empty() && read(files).known());
    }
}

// What was started before the file could be read is the newest, and nothing in the file is lost.
TEST(a_file_that_cannot_be_read_is_not_written_over) {
    MemoryFiles files;
    PlayedGames before = read(files);
    for (const char* game : {"a", "b", "c"}) before.started({.game = game});
    CHECK(save(before, files));

    PlayedGames games;
    files.failAt = files.calls + 1;
    CHECK(!rb::read_played(files));
    games.started({.game = "d"});
    games.started({.game = "a", .when = 9});
    CHECK(games.changed() && !games.to_write());
    games.take(*rb::read_played(files));
    CHECK(order(games) == "a d c b" && games.of("a")->times == 2 && games.of("a")->when == 9);
    CHECK(save(games, files) && order(read(files)) == "a d c b");
}

TEST(a_failed_write_can_be_tried_again) {
    PlayedGames games;
    games.take("");
    games.started({.game = "a"});
    CHECK(games.to_write() && games.changed());
    games.written(games.version());
    CHECK(!games.to_write() && !games.changed());
}

TEST(only_the_oldest_go) {
    PlayedGames games;
    games.take("");
    for (size_t i = 0; i < PlayedGames::most + 2; ++i) games.started({.game = std::to_string(i)});
    CHECK(games.games().size() == PlayedGames::most && !games.of("1") && games.of("2"));
}

TEST(the_turns_of_one_server) {
    PlayedGames games;
    games.take("");
    for (const auto& [server, id] : {std::pair{"one", 7}, {"two", 7}, {"one", 3}}) games.started({.game = rb::game_key(server, id)});
    CHECK((games.turns("one") == std::map<int, uint32_t>{{7, 1}, {3, 3}}) && (games.turns("two") == std::map<int, uint32_t>{{7, 2}}));
}

TEST(two_that_turn_out_to_be_one_game) {
    PlayedGames games;
    games.take("");
    for (const char* game : {"own:a", "b", "own:a", "c", "home:7", "home:7", "home:7"}) games.started({.game = game, .file = std::string("ms0:/") + game});
    games.started({.game = "own:d", .file = "MS0:/D"});
    const uint32_t last = games.turn_of("home:7");
    games.join("own:a", "home:7");
    CHECK(order(games) == "own:d home:7 c b" && games.of("home:7")->times == 5 && games.turn_of("home:7") == last);
    // The own one was the last.
    games.join("own:d", "home:7");
    CHECK(order(games) == "home:7 c b" && games.of("home:7")->times == 6);
    games.join("c", "home:9");
    CHECK(order(games) == "home:7 home:9 b");
    CHECK(games.to_write());
    games.written(games.version());
    games.join("x", "b");
    CHECK(!games.changed() && order(games) == "home:7 home:9 b");
    CHECK(games.turns_of_files().at("ms0:/d") == games.turn_of("home:7"));
}

TEST_MAIN
