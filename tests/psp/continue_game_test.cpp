// What "Continue" offers: the order of the starts, and what is still here. All names are made up.
#include "../../core/source/continue_game.hpp"
#include "../../core/source/my_games.hpp"
#include "../../core/source/own_games.hpp"
#include "../../core/source/played.hpp"
#include "../check.hpp"

using rb::OwnGame;

namespace {

const std::string server = "0123456789abcdef", other = "fedcba9876543210";

struct Shelf {
    rb::PlayedGames played;
    rb::MyGames romms;
    rb::OwnGames own;
    Shelf() {
        played.take("");
        romms.begin(server);
        romms.take("");
        own.begin(server);
        own.take("");
    }
    Shelf& romm(int id) {
        rb::Game game;
        game.rom = {.id = id, .name = "Game", .platformSlug = "psp", .cover = "", .files = {}};
        game.onThisPs3 = true;
        CHECK(romms.put(game, "PSP"));
        return *this;
    }
    int put(const std::string& path, OwnGame::Kind kind = OwnGame::Disc, int rom = 0) {
        own.put({.kind = kind, .path = path, .slug = "psp", .title = "Mine"}, rom);
        own.settle(romms);
        return own.entry(own.size() - 1) ? -static_cast<int>(own.size()) - 1 : 0;
    }
    Shelf& start(const std::string& key, const std::string& file, uint64_t when = 0) {
        played.started({.game = key, .when = when, .file = file});
        return *this;
    }
    std::vector<int> ids() const {
        std::vector<int> all;
        for (const rb::Started& one : rb::started_games(played, romms, own)) all.push_back(one.id);
        return all;
    }
};
using Ids = std::vector<int>;

}  // namespace

TEST(nothing_was_played) {
    Shelf shelf;
    shelf.romm(5).put("ms0:/ISO/a.iso");
    CHECK(shelf.ids().empty());
}

// Never set, set back, or far in the future.
TEST(the_order_is_that_of_the_starts) {
    Shelf shelf;
    shelf.romm(5).romm(6).romm(7);
    for (const auto& [id, when] : {std::pair(5, 4'000'000'000u), std::pair(6, 0u), std::pair(7, 100u)}) shelf.start(rb::game_key(server, id), "", when);
    CHECK(shelf.ids() == Ids({7, 6, 5}));
    shelf.start(rb::game_key(server, 5), "", 1);
    CHECK(shelf.ids() == Ids({5, 7, 6}));
    const auto last = rb::started_games(shelf.played, shelf.romms, shelf.own).at(0);
    CHECK(rb::played_at(shelf.played, last.turn)->when == 1 && !rb::played_at(shelf.played, 99));
}

TEST(only_what_is_here) {
    Shelf shelf;
    shelf.romm(5);
    const int disc = shelf.put("ms0:/ISO/Mine.iso"), program = shelf.put("ms0:/PSP/GAME/Tool", OwnGame::Eboot);
    shelf.start(rb::game_key(server, 5), "ms0:/ISO/5.iso").start(rb::own_key("ms0:/ISO/Mine.iso"), "ms0:/ISO/MINE.ISO");
    shelf.start(rb::own_key("ms0:/PSP/GAME/Tool"), "ms0:/PSP/GAME/Tool/EBOOT.PBP").start(rb::own_key("ms0:/ISO/gone.iso"), "ms0:/ISO/gone.iso");
    shelf.start(rb::game_key(server, 9), "ms0:/ISO/9.iso").start("", "");
    CHECK(shelf.ids() == Ids({program, disc, 5}));
}

// The same number of another server is another game, but a file is the same game whatever it was started as.
TEST(another_server) {
    Shelf shelf;
    shelf.romm(5);
    const int mine = shelf.put("ms0:/ISO/Mine.iso");
    shelf.start(rb::own_key("ms0:/ISO/Mine.iso"), "ms0:/ISO/Mine.iso").start(rb::game_key(other, 5), "ms0:/ISO/5.iso");
    CHECK(shelf.ids() == Ids({mine}));
    shelf.start(rb::game_key(other, 8), "ms0:/ISO/Mine.iso");
    CHECK(shelf.ids() == Ids({mine}));
}

// One that MyGames has is only there as that.
TEST(a_file_of_a_known_game) {
    Shelf shelf;
    shelf.romm(5).put("ms0:/ISO/Mine.iso", OwnGame::Disc, 5);
    shelf.start(rb::own_key("ms0:/ISO/Mine.iso"), "ms0:/ISO/Mine.iso");
    CHECK(shelf.ids().empty());
    shelf.start(rb::game_key(server, 5), "ms0:/ISO/Mine.iso");
    CHECK(shelf.ids() == Ids({5}));
}

TEST(many_that_are_gone_hide_none) {
    Shelf shelf;
    for (int id = 1; id <= 80; ++id) shelf.romm(id).start(rb::game_key(server, id), "");
    for (int i = 0; i < 300; ++i) shelf.start(rb::own_key("ms0:/ISO/" + std::to_string(i)), "ms0:/ISO/" + std::to_string(i));
    CHECK(shelf.ids().size() == rb::mostStarted && shelf.ids().front() == 80);
}

TEST(the_file_of_the_last_time) {
    using Files = std::vector<rb::GameFile>;
    const Files discs = {{"ms0:/ISO/Saga (Disc 1).iso"}, {"ms0:/ISO/Saga (Disc 2).cso"}};
    CHECK(rb::same_file(false, discs, "ms0:/ISO/Saga (Disc 1).iso") == &discs[0]);
    CHECK(rb::same_file(false, discs, "ms0:/ISO/CAT_RPG/Saga (Disc 2).iso") == &discs[1]);
    CHECK(!rb::same_file(false, discs, "ms0:/ISO/Saga (Disc 3).iso"));
    // All EBOOTs have the same name.
    const Files eboots = {{"ms0:/PSP/GAME/SLES00001/EBOOT.PBP"}};
    CHECK(!rb::same_file(false, eboots, "ms0:/PSP/GAME/SLES00002/EBOOT.PBP"));
    CHECK(rb::same_file(false, eboots, "ms0:/PSP/GAME/CAT_RPG/SLES00001/EBOOT.PBP") == &eboots[0]);
    // The game has no other one.
    CHECK(rb::same_file(true, eboots, "ms0:/PSP/GAME/SLES00002/EBOOT.PBP") == &eboots[0]);
}

TEST(the_message_has_the_name) {
    CHECK(rb::with_name("This game isn't there.", "Alpha") == "Alpha isn't there.");
    CHECK(rb::with_name("This game's file has changed.", "Alpha") == "Alpha's file has changed.");
    CHECK(rb::with_name("The stick is full.", "Alpha") == "The stick is full.");
    const std::string umlauts = rb::with_name("This game isn't there.", [] {
        std::string name = "x";
        for (int i = 0; i < 50; ++i) name += "\u00fc";
        return name;
    }());
    CHECK(umlauts.ends_with("\u00fc\u2026 isn't there.") && umlauts.size() < 80);
}

TEST_MAIN
