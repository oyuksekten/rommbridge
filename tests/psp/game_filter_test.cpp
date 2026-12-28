// What a PSP finds out itself about the games of a list: which are here, and which fit.
#include "../check.hpp"
#include "../../core/source/game_filter.hpp"

#include <numeric>

using rb::filter_text;
using rb::GameFilter;
using rb::LocalFilter;
using Here = GameFilter::Here;
using Ids = std::vector<int>;
using Letters = std::vector<rb::Letter>;

namespace {

LocalFilter::Found game(int id, bool here, uint64_t need = 1000) {
    rb::Rom rom{};
    rom.id = id;
    rom.name = rom.fsName = "Game " + std::to_string(id);
    rom.cover = "cover";
    rom.files.push_back({.id = id * 10, .name = "a.iso", .folder = "", .category = "game", .size = need, .updatedAt = "then", .sha1 = "a", .md5 = "b", .missing = false});
    return {std::move(rom), here, need};
}
// Six games: A A B B C C. The even ones are here.
struct Six : LocalFilter {
    Six() {
        open(1);
        list({{16, 11, 14, 13, 12, 15}, {{'A', 0}, {'B', 2}, {'C', 4}}});
    }
    void look(size_t most = 2) {
        std::vector<Found> games;
        for (const int id : next(most)) games.push_back(game(id, id % 2 == 0, static_cast<uint64_t>(id) * 1024));
        found(games, true);
    }
    void look_at_all() {
        while (!done()) look();
    }
};

}  // namespace

TEST(texts) {
    CHECK(filter_text({}).empty());
    CHECK(filter_text({.server = {.genre = "Puzzle", .region = "Europe"}}) == "Puzzle, Europe");
    CHECK(filter_text({.here = Here::No, .fits = true, .server = {.players = "1-4", .favourites = true}}) == "Not on this PSP, Fits, 1-4 players, Favourites in RomM");
    CHECK(filter_text({.favourites = true, .server = {.genre = "Puzzle"}}) == "Favourites, Puzzle");
    CHECK(GameFilter{.favourites = true}.local() && GameFilter{.favourites = true}.count() == 1 && !GameFilter{.server = {.favourites = true}}.local());
    CHECK(filter_text({.here = Here::Yes, .server = {.players = "1"}}) == "On this PSP, 1 player");
    CHECK(!GameFilter().any() && GameFilter{.fits = true}.local() && !GameFilter{.server = {.region = "x"}}.local());
}

TEST(in_the_lists_order_and_as_far_as_it_has_looked) {
    Six six;
    six.choose(Here::Yes, false);
    CHECK(six.matching().ids.empty() && six.next(2) == Ids({16, 11}) && six.looked() == 0);
    six.look();
    CHECK(six.matching().ids == Ids({16}) && six.next(9) == Ids({14, 13, 12, 15}) && six.looked() == 2 && !six.done());
    six.look_at_all();
    CHECK(six.matching() == rb::RomOrder({{16, 14, 12}, {{'A', 0}, {'B', 1}, {'C', 2}}}) && six.next(9).empty());
    six.choose(Here::No, false);
    CHECK(six.matching().ids == Ids({11, 13, 15}));
    // Another order, and a list that has only some of them: nothing is looked at again.
    six.list({{12, 13, 16}, {{'C', 0}, {'B', 1}, {'A', 2}}});
    CHECK(six.done() && six.matching() == rb::RomOrder({{13}, {{'B', 0}}}));
    CHECK(six.next(9, [](int id) { return id == 5; }).empty());
    six.open(1);
    CHECK(six.done() && six.total() == 3);
    six.open(2);
    six.list({{16}});
    CHECK(six.next(9) == Ids({16}));
}

TEST(what_fits) {
    Six six;
    six.look_at_all();
    six.choose(Here::Any, true);
    CHECK(six.matching().ids.empty());  // nobody knows how much is free
    six.room(13 * 1024);
    CHECK(six.matching().ids == Ids({11, 13, 12}));
    CHECK(six.room(13 * 1024 - 1) && !six.room(13 * 1024 - 1));
    CHECK(six.matching().ids == Ids({11, 12}));
    six.room(0);
    CHECK(six.matching().ids.empty());
    six.room(UINT64_MAX - 1);
    CHECK(six.matching().ids.size() == 6);
    six.found({game(11, false, LocalFilter::never), game(13, false, uint64_t{1} << 50), game(12, false, 1025)}, true);
    CHECK(six.matching().ids == Ids({16, 14, 13, 12, 15}));
    six.room(1024);
    CHECK(six.matching().ids.empty());
    six.choose(Here::Yes, true);
    six.room(14 * 1024);
    CHECK(six.matching().ids == Ids({14}));
}

// A look is only needed when the drive has a say too, and then only at the favourites.
TEST(favourites) {
    Six six;
    six.choose(Here::Any, false, Ids{12, 13, 16, 99});
    CHECK(six.on() && six.done() && six.next(9).empty() && six.matching() == rb::RomOrder({{16, 13, 12}, {{'A', 0}, {'B', 1}, {'C', 2}}}));
    six.choose(Here::Yes, false, Ids{12, 13, 16, 99});
    CHECK(!six.done() && six.looked() == 3 && six.next(9) == Ids({16, 13, 12}) && six.matching().ids.empty());
    six.look_at_all();
    CHECK(six.matching().ids == Ids({16, 12}));
    six.leave_out({16});
    CHECK(six.matching().ids == Ids({12}));
    six.choose(Here::Any, false, Ids{12, 16});
    CHECK(six.matching().ids == Ids({12}));  // that one can't be shown
    six.choose(Here::Any, false, Ids{});
    CHECK(six.done() && six.matching().ids.empty());
    six.choose(Here::Any, false);
    CHECK(!six.on() && !six.done());
}

TEST(games_in_the_queue) {
    Six six;
    six.look_at_all();
    six.choose(Here::Any, true);
    CHECK(six.room(12 * 1024, {{11, false}, {15, true}}) && six.matching().ids == Ids({12, 15}));
    CHECK(!six.room(12 * 1024, {{11, false}, {15, true}}) && six.room(12 * 1024) && six.matching().ids == Ids({11, 12}));
    six.choose(Here::No, true);
    six.room(0, {{15, true}, {16, true}});
    CHECK(six.matching().ids == Ids({15}));
}

TEST(something_has_changed) {
    Six six;
    six.look_at_all();
    six.choose(Here::Yes, false);
    // They stay until they were looked at.
    CHECK(six.looked() == 6);
    six.look_again({14, 99});
    CHECK(six.next(9) == Ids({14}) && six.matching().ids == Ids({16, 14, 12}) && six.looked() == 5);
    six.found({game(14, false)}, true);
    CHECK(six.done() && six.looked() == 6 && six.matching().ids == Ids({16, 12}));
    six.leave_out({16});
    CHECK(six.done() && six.matching().ids == Ids({12}));
    six.choose(Here::No, false);
    CHECK(six.matching().ids == Ids({11, 14, 13, 15}));
    six.look_again_at_all();
    CHECK(six.looked() == 0 && six.next(9).size() == 6 && six.matching().ids.size() == 4);
    six.found({game(11, false), game(11, true)}, true);  // the last one counts
    CHECK(six.looked() == 1 && six.matching().ids == Ids({14, 13, 15}));
    six.list({{11, 12}});
    CHECK(six.looked() == 1);
    six.close_list();
    CHECK(six.looked() == 0);
}

TEST(a_look_that_was_not_whole) {
    Six six;
    six.look_at_all();
    six.choose(Here::Yes, false);
    six.found({game(16, false), game(11, false), game(13, true)}, false);
    CHECK(six.matching().ids == Ids({16, 14, 13, 12}) && six.done() && six.looked() == 6);
    six.look_again_at_unsure();
    CHECK(six.next(9) == Ids({16, 11}) && six.looked() == 4);
}

TEST(the_games_that_are_here) {
    Six six;
    six.look_at_all();
    std::vector<rb::Rom> here = six.games_here();
    CHECK(here.size() == 3 && here[0].id == 12 && here[0].fsName == "Game 12" && here[0].files.at(0).name == "a.iso" && here[0].files[0].size > 0);
    CHECK(here[0].cover.empty() && here[0].files[0].sha1.empty() && here[0].files[0].updatedAt.empty());
    six.found({game(12, false)}, true);
    CHECK(six.games_here().size() == 2 && six.done());
    // More than are kept: the others have to come once more.
    const int many = static_cast<int>(LocalFilter::mostHere) + 20;
    Ids ids(static_cast<size_t>(many));
    std::iota(ids.begin(), ids.end(), 100);
    std::vector<LocalFilter::Found> games;
    for (const int id : ids) games.push_back(game(id, true));
    six.open(3);
    six.list({ids});
    six.found(games, true);
    CHECK(six.looked() == ids.size());
    CHECK(six.done() && six.games_here().size() == LocalFilter::mostHere && six.next(100).size() == 20 && six.looked() == LocalFilter::mostHere);
}

TEST_MAIN
