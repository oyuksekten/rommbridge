#include "../core/source/library.hpp"
#include "check.hpp"
#include "short_memory.hpp"

#include <algorithm>
#include <functional>
#include <set>

using rb::Game;
using rb::GameList;
using rb::GamePart;
using rb::Letter;
using sbui::Move;

namespace {
const std::vector<Letter> someLetters = {{'#', 0}, {'A', 12}, {'M', 500}, {'Z', 990}};

GamePart part(int first, int total) {
    GamePart part{.games = {}, .total = total, .letters = {}};
    for (int place = first; place < std::min(first + GameList::perLoad, total); place++) {
        Game game{};
        game.rom.id = place;
        game.rom.name = "Game " + std::to_string(place);
        part.games.push_back(std::move(game));
    }
    return part;
}

GamePart with_letters(int first, int total, std::vector<Letter> letters = someLetters) {
    GamePart result = part(first, total);
    result.letters = std::move(letters);
    return result;
}

GameList list_of(int total) {
    GameList list;
    list.put(0, part(0, total));
    return list;
}

// Loads everything the list asks for. Returns the parts in that order.
std::vector<int> serve(GameList& list, int total) {
    std::vector<int> asked;
    while (const auto wanted = list.wanted()) {
        asked.push_back(*wanted);
        if (asked.size() > 10) break;
        list.put(*wanted, list.letters_wanted() ? with_letters(*wanted, total) : part(*wanted, total));
    }
    return asked;
}

void go(GameList& list, Move move, int times) {
    for (int i = 0; i < times; i++) list.move(move);
}

bool is(const GameList& list, int cursor, int first) { return list.cursor() == cursor && list.first() == first; }
bool holds(const std::vector<int>& places, int place) { return std::ranges::find(places, place) != places.end(); }
}  // namespace

TEST(first_part_then_ahead) {
    GameList list;
    CHECK(list.total() == -1);
    CHECK(list.wanted() == 0);
    CHECK(!list.letters_wanted());
    list.put(0, part(0, 1000));
    CHECK(list.total() == 1000);
    CHECK(list.wanted() == 25);
    list.put(25, part(25, 1000));
    CHECK(!list.wanted());
    CHECK(list.at(30) && list.at(30)->rom.id == 30);
}

TEST(two_full_rows) {
    GameList list = list_of(1000);
    for (int i = 1; i <= 5; i++) {
        CHECK(list.move(Move::Down));
        CHECK(is(list, i * 5, (i - 1) * 5));
    }
    for (int place : {20, 15, 10}) {
        CHECK(list.move(Move::Up));
        CHECK(is(list, place, place));
    }
}

TEST(edges) {
    GameList list = list_of(12);
    go(list, Move::Right, 2);
    CHECK(list.move(Move::Up) && is(list, 2, 0));
    go(list, Move::Right, 2);
    CHECK(list.move(Move::Right) && is(list, 4, 0));
    go(list, Move::Left, 1);
    go(list, Move::Down, 1);
    CHECK(is(list, 8, 0));
    CHECK(list.move(Move::Down) && is(list, 11, 5));
    CHECK(list.move(Move::Down) && is(list, 11, 5));
    CHECK(list.move(Move::Right) && is(list, 11, 5));
    go(list, Move::Up, 1);
    go(list, Move::Left, 1);
    CHECK(!list.move(Move::Left) && is(list, 5, 5));

    GameList empty = list_of(0);
    CHECK(empty.total() == 0 && !empty.wanted());
    CHECK(!empty.move(Move::Left));
    for (const Move move : {Move::Up, Move::Down, Move::Right}) CHECK(empty.move(move));
    empty.jump(true);
    empty.jump(false);
    CHECK(is(empty, 0, 0) && empty.pictures().empty());
}

TEST(rushing_skips_parts) {
    GameList list = list_of(1000);
    go(list, Move::Down, 100);
    CHECK(is(list, 500, 495));
    CHECK(!list.at(0) && !list.loaded(0));
    CHECK(serve(list, 1000) == std::vector{500, 475, 525, 450});
}

TEST(the_direction_of_the_last_move_comes_first) {
    GameList list = list_of(1000);
    go(list, Move::Down, 102);
    go(list, Move::Up, 1);
    CHECK(is(list, 505, 505));
    CHECK(list.move(Move::Right) && list.move(Move::Left));  // these don't scroll, so they don't count
    CHECK(serve(list, 1000) == std::vector{500, 475, 525});
}

TEST(letters) {
    GameList list;
    list = GameList(true);  // as when another list is opened
    CHECK(list.letters_wanted());
    list.put(0, with_letters(0, 1000));
    CHECK(!list.letters_wanted());
    CHECK(list.letters() == someLetters && list.letter() == '#');
    list.jump(true);
    CHECK(is(list, 12, 10) && list.letter() == 'A');
    list.jump(true);
    CHECK(is(list, 500, 500) && !list.loaded(500) && list.wanted() == 500);
    list.jump(true);
    CHECK(is(list, 990, 990) && list.letter() == 'Z');
    list.jump(true);
    CHECK(is(list, 990, 990));
    list.jump(false);
    CHECK(is(list, 500, 500));
    go(list, Move::Down, 2);
    CHECK(list.cursor() == 510 && list.letter() == 'M');
    list.jump(false);
    CHECK(is(list, 12, 10));
    list.jump(false);
    go(list, Move::Down, 1);
    CHECK(list.cursor() == 5);
    list.jump(false);
    CHECK(is(list, 0, 0));
}

TEST(jump_into_the_last_row) {
    GameList list(true);
    list.put(0, with_letters(0, 998, {{'A', 0}, {'Z', 996}}));
    list.jump(true);
    CHECK(is(list, 996, 990));
}

TEST(pages) {
    GameList list = list_of(1000);
    go(list, Move::Down, 1);
    go(list, Move::Right, 2);
    go(list, Move::Down, 1);
    go(list, Move::Up, 1);
    CHECK(is(list, 7, 5));
    list.page(true);
    CHECK(is(list, 17, 15));
    go(list, Move::Up, 1);
    go(list, Move::Down, 2);
    CHECK(is(list, 22, 15));
    list.page(true);
    CHECK(is(list, 32, 25));  // the same spot on the screen
    list.page(false);
    list.page(false);
    CHECK(is(list, 12, 5));
    list.page(false);
    CHECK(is(list, 2, 0));
    list.page(false);
    CHECK(is(list, 0, 0));
    list.page(false);
    CHECK(is(list, 0, 0));

    GameList second = list_of(1000);  // from the lower row of the first page
    go(second, Move::Down, 1);
    second.page(false);
    CHECK(is(second, 0, 0));
}

TEST(pages_at_the_end) {
    GameList list = list_of(33);
    go(list, Move::Right, 4);
    for (const auto& [cursor, first] : {std::pair{14, 10}, {24, 20}, {32, 25}, {32, 25}}) {
        list.page(true);
        CHECK(is(list, cursor, first));
    }
    list.page(false);
    CHECK(is(list, 22, 15));

    GameList twelve = list_of(12);
    twelve.page(true);
    CHECK(is(twelve, 10, 5));
    twelve.page(false);
    CHECK(is(twelve, 0, 0));
    go(twelve, Move::Right, 3);
    twelve.page(true);
    CHECK(is(twelve, 11, 5));

    GameList three = list_of(3);
    three.page(true);
    CHECK(is(three, 2, 0));
    GameList empty = list_of(0), unknown;
    for (GameList* none : {&empty, &unknown}) {
        none->page(true);
        none->page(false);
        CHECK(is(*none, 0, 0));
    }
}

TEST(pages_before_their_games) {
    GameList list = list_of(1000);
    for (int i = 0; i < 30; i++) list.page(true);
    CHECK(is(list, 300, 300) && !list.loaded(300) && list.pictures().empty());
    CHECK(serve(list, 1000) == std::vector{300, 325, 275});
    for (int i = 0; i < 10; i++) list.page(false);
    CHECK(is(list, 200, 200));
    CHECK(serve(list, 1000) == std::vector{200, 175, 225});  // now back is the way the player goes
}

TEST(no_letters) {
    GameList list(true);
    list.put(0, with_letters(0, 10, {}));  // asked for, but RomM gave none
    CHECK(!list.letters_wanted() && !list.wanted());
    go(list, Move::Down, 1);
    list.jump(true);
    list.jump(false);
    CHECK(is(list, 5, 0) && list.letter() == 0);
}

// Without this the same part would be asked for again and again.
TEST(letters_that_never_come) {
    GameList list(true);
    list.put(0, part(0, 10));  // no answer about letters
    CHECK(list.letters_wanted() && list.wanted() == 0);
    list.put(0, with_letters(0, 10, {}));  // an answer: there are none
    CHECK(!list.letters_wanted() && !list.wanted() && list.letters().empty());
}

TEST(letters_with_the_same_place) {
    GameList list(true);
    list.put(0, with_letters(0, 100, {{'A', 0}, {'B', 40}, {'C', 40}, {'D', 80}}));
    for (const int place : {40, 80}) {
        list.jump(true);
        CHECK(list.cursor() == place);
    }
    list.jump(false);
    CHECK(list.cursor() == 40);
    list.jump(false);
    CHECK(list.cursor() == 0);
}

TEST(a_total_that_cannot_be_right) {
    constexpr int most = 2147483647;
    GameList list;
    list.put(0, part(0, 60));
    GamePart answer = part(0, 60);
    answer.total = most;
    list.put(0, std::move(answer));
    CHECK(list.total() == GameList::mostGames);
    go(list, Move::Down, GameList::mostGames / rb::coverShape.columns + 5);
    CHECK(list.cursor() == GameList::mostGames - rb::coverShape.columns);
    CHECK(list.wanted() == GameList::mostGames - GameList::perLoad);
    CHECK(list.pictures().empty());
    list.put(GameList::mostGames - GameList::perLoad, with_letters(0, most));  // the same total again
    CHECK(list.loaded(list.cursor()) && list.total() == GameList::mostGames);
}

TEST(library_changed) {
    GameList list(true);
    list.put(0, with_letters(0, 1000));
    go(list, Move::Down, 199);
    go(list, Move::Right, 4);
    CHECK(list.cursor() == 999);
    list.put(950, part(950, 1000));
    CHECK(list.loaded(950) && !list.letters_wanted());
    list.put(975, part(975, 980));
    CHECK(list.total() == 980);
    CHECK(is(list, 979, 970));
    CHECK(!list.loaded(950) && list.loaded(979) && !list.loaded(980));
    CHECK(list.letters().empty() && list.letter() == 0 && list.letters_wanted());
    CHECK(list.wanted() == 950);
}

TEST(library_became_much_smaller) {
    GameList list(true);
    list.put(0, with_letters(0, 1000));
    go(list, Move::Down, 199);
    list.put(975, part(975, 30));
    CHECK(list.total() == 30 && is(list, 29, 20));
    CHECK(serve(list, 30) == std::vector{25, 0});
    CHECK(list.at(29) && !list.letters_wanted());
    list.put(25, part(25, 0));
    CHECK(list.total() == 0 && is(list, 0, 0) && !list.wanted());
}

TEST(small_changed_list_gets_its_letters) {
    GameList list(true);
    list.put(0, with_letters(0, 10, {{'A', 0}}));
    CHECK(!list.wanted());
    list.put(0, part(0, 11));
    CHECK(list.wanted() == 0 && list.letters_wanted());
    list.put(0, with_letters(0, 11, {{'A', 0}}));
    CHECK(!list.wanted() && list.letter() == 'A');
}

TEST(late_part_is_dropped) {
    GameList list(true);
    list.put(0, with_letters(0, 1000));
    list.jump(true);
    list.jump(true);
    list.put(25, part(25, 1000));
    CHECK(list.cursor() == 500 && !list.loaded(25));
    // Also when it has other news: a part that is near will bring it too.
    list.put(25, part(25, 900));
    CHECK(list.total() == 1000 && !list.loaded(25));
}

TEST(place_without_a_game) {
    GameList list;
    GamePart answer = part(0, 1000);
    answer.games[3].reset();
    list.put(0, std::move(answer));
    CHECK(list.loaded(3) && !list.at(3));
    CHECK(list.at(2)->rom.id == 2 && list.at(4)->rom.id == 4);
    CHECK(!holds(list.pictures(), 3));
    int count = 0;
    list.each([&](Game& game) {
        game.onThisPs3 = true;
        count++;
    });
    CHECK(count == 24 && list.at(4)->onThisPs3);
}

// Otherwise the list would ask for the same part for ever.
TEST(answer_with_too_few_games) {
    GameList list;
    GamePart answer = part(0, 20);
    answer.games.resize(8);
    list.put(0, std::move(answer));
    CHECK(list.loaded(19) && !list.at(19) && !list.loaded(20));
    CHECK(!list.wanted());
}

TEST(nearest_pictures) {
    GameList list(true);
    list.put(0, with_letters(0, 1000));
    list.jump(true);
    list.jump(true);
    CHECK(list.pictures().empty());
    serve(list, 1000);
    const std::vector<int> places = list.pictures();
    CHECK(places.size() == 24);
    CHECK(std::vector(places.begin(), places.begin() + 5) == std::vector{500, 501, 502, 503, 504});
    CHECK(holds(places, 519) && holds(places, 498));
    CHECK(!holds(places, 499) && !holds(places, 520));

    go(list, Move::Right, 2);
    std::vector<int> same = list.pictures();
    CHECK(same.at(0) == 502 && same.at(1) == 500);
    std::ranges::sort(same);
    std::vector<int> before = places;
    std::ranges::sort(before);
    CHECK(same == before);  // moving inside a row drops no picture
}

TEST(thousands) {
    GameList list;
    size_t most = 0;
    for (int i = 0; i < 1100; i++) {
        serve(list, 5000);
        size_t loaded = 0;
        for (int place = 0; place < 5000; place++) loaded += list.loaded(place);
        most = std::max(most, loaded);
        for (int place = list.first(); place < std::min(list.first() + rb::coverShape.shown, 5000); place++)
            CHECK(list.at(place) && list.at(place)->rom.id == place);
        list.move(Move::Down);
    }
    CHECK(most == 100);
    CHECK(is(list, 4995, 4990));
    go(list, Move::Right, 4);
    CHECK(list.cursor() == 4999);
}

// ---- The same as a list: one column with eight rows

namespace {
GameList rows_of(int total, bool withLetters = false) {
    GameList list(withLetters);
    list.shape(rb::listShape);
    list.put(0, withLetters ? with_letters(0, total) : part(0, total));
    return list;
}
bool on_screen(const GameList& list, const rb::GameShape& shape) {
    return list.first() % shape.columns == 0 && list.cursor() >= list.first() && list.cursor() < list.first() + shape.page();
}
std::set<int> parts_of(const GameList& list, int total) {
    std::set<int> parts;
    for (int part = 0; part < total; part += GameList::perLoad)
        if (list.loaded(part)) parts.insert(part);
    return parts;
}
}  // namespace

TEST(list_moves_by_rows) {
    GameList list = rows_of(1000);
    go(list, Move::Down, 7);
    CHECK(is(list, 7, 0));
    CHECK(list.move(Move::Down) && is(list, 8, 1));
    CHECK(list.move(Move::Right) && is(list, 8, 1));
    CHECK(!list.move(Move::Left) && is(list, 8, 1));
    go(list, Move::Up, 7);
    CHECK(is(list, 1, 1));
    CHECK(list.move(Move::Up) && list.move(Move::Up) && is(list, 0, 0));
}

TEST(list_ends) {
    GameList list = rows_of(12);
    go(list, Move::Down, 20);
    CHECK(is(list, 11, 4));
    GameList three = rows_of(3);
    go(three, Move::Down, 5);
    CHECK(is(three, 2, 0));
    three.page(true);
    CHECK(is(three, 2, 0));
    GameList empty = rows_of(0);
    CHECK(empty.total() == 0 && !empty.wanted() && !empty.move(Move::Left) && empty.move(Move::Down) && empty.move(Move::Right));
    empty.page(true);
    empty.jump(true);
    CHECK(is(empty, 0, 0) && empty.pictures().empty());
}

TEST(list_loads_what_is_near) {
    GameList list = rows_of(1000);
    CHECK(serve(list, 1000) == std::vector{25});
    go(list, Move::Down, 500);
    CHECK(is(list, 500, 493) && !list.loaded(0));
    CHECK(serve(list, 1000) == std::vector{500, 475, 525, 450});
    for (int i = 0; i < 30; i++) list.page(false);
    CHECK(is(list, 260, 253));
    CHECK(serve(list, 1000) == std::vector{250, 225, 275});
}

TEST(list_letters) {
    GameList list = rows_of(1000, true);
    for (const int place : {12, 500, 990}) {
        list.jump(true);
        CHECK(is(list, place, place));
    }
    go(list, Move::Down, 3);
    CHECK(is(list, 993, 990) && list.letter() == 'Z');
    list.jump(false);
    CHECK(is(list, 500, 500) && list.letter() == 'M');
    GameList last(true);
    last.shape(rb::listShape);
    last.put(0, with_letters(0, 998, {{'A', 0}, {'Z', 996}}));
    last.jump(true);
    CHECK(is(last, 996, 990));
}

TEST(list_pages) {
    GameList list = rows_of(1000);
    go(list, Move::Down, 3);
    for (const auto& [cursor, first] : {std::pair{11, 8}, {19, 16}}) {
        list.page(true);
        CHECK(is(list, cursor, first));
    }
    for (const auto& [cursor, first] : {std::pair{11, 8}, {3, 0}, {0, 0}, {0, 0}}) {
        list.page(false);
        CHECK(is(list, cursor, first));
    }
    GameList twenty = rows_of(20);
    go(twenty, Move::Down, 3);
    for (const auto& [cursor, first] : {std::pair{11, 8}, {19, 12}, {19, 12}}) {
        twenty.page(true);
        CHECK(is(twenty, cursor, first));
    }
    twenty.page(false);
    CHECK(is(twenty, 11, 4));
}

TEST(list_changed_and_became_smaller) {
    GameList list = rows_of(1000, true);
    go(list, Move::Down, 999);
    list.put(975, part(975, 980));
    CHECK(list.total() == 980 && is(list, 979, 972) && list.letters().empty() && list.letters_wanted());
    list.put(975, part(975, 5));
    CHECK(list.total() == 5 && is(list, 4, 0));
}

TEST(pictures_around_the_cursor) {
    GameList list = rows_of(1000, true);
    CHECK((list.pictures_around(3, 2) == std::vector{0, 1, 2, 3}));
    list.move(Move::Down);
    list.move(Move::Down);
    CHECK((list.pictures_around(3, 1) == std::vector{2, 3, 4, 5, 1}));
    list.move(Move::Up);
    CHECK((list.pictures_around(3, 2) == std::vector{1, 0, 2, 3}));  // the other way now
}
TEST(list_pictures) {
    GameList list = rows_of(1000, true);
    list.jump(true);
    list.jump(true);
    CHECK(list.pictures().empty());
    serve(list, 1000);
    CHECK((list.pictures() == std::vector{500, 501, 502, 503, 504, 505, 506, 507, 508, 509, 510, 511, 512}));
    list.move(Move::Up);
    CHECK((list.pictures() == std::vector{499, 500, 501, 502, 503, 504, 505, 506, 498, 497, 496, 495, 494}));
}

TEST(list_of_thousands) {
    GameList list;
    list.shape(rb::listShape);
    size_t most = 0;
    for (int i = 0; i < 1100; i++) {
        serve(list, 1050);
        most = std::max(most, parts_of(list, 1050).size());
        for (int place = list.first(); place < std::min(list.first() + 8, 1050); place++) CHECK(list.at(place) && list.at(place)->rom.id == place);
        list.move(Move::Down);
    }
    CHECK(most == 4 && is(list, 1049, 1042));
}

TEST(another_shape_keeps_the_game_and_what_is_here) {
    for (const int place : {0, 7, 500, 999}) {
        GameList list(true);
        serve(list, 1000);
        go(list, Move::Down, place / 5);
        go(list, Move::Right, place % 5);
        serve(list, 1000);
        CHECK(list.cursor() == place);
        for (const rb::GameShape& shape : {rb::listShape, rb::coverShape, rb::listShape, rb::coverShape}) {
            const std::set<int> before = parts_of(list, 1000);
            list.shape(shape);
            CHECK(list.cursor() == place && on_screen(list, shape) && list.at(place)->rom.id == place);
            CHECK(list.letters() == someLetters && !list.letters_wanted());
            for (const int asked : serve(list, 1000)) CHECK(!before.contains(asked));
            for (const int part : parts_of(list, 1000)) CHECK(part > place - 100 && part < place + 100);
            CHECK(parts_of(list, 1000).size() <= 4);
        }
    }
}

// From everywhere, and in both directions: going there and back asks for nothing twice.
TEST(another_shape_never_loads_again) {
    for (const int total : {3, 12, 60, 200, 203}) {
        for (const bool forward : {true, false}) {
            GameList list;
            serve(list, total);
            if (!forward)
                for (int i = 0; i < 50; i++) list.move(Move::Down);
            for (int step = 0; step < 50; step++) {
                for (int column = 0; column < 5; column++) {
                    serve(list, total);
                    std::set<int> had = parts_of(list, total);
                    const int cursor = list.cursor();
                    GameList other = list;
                    for (int i = 0; i < 4; i++) {
                        other.shape(i % 2 == 0 ? rb::listShape : rb::coverShape);
                        CHECK(other.cursor() == cursor && on_screen(other, i % 2 == 0 ? rb::listShape : rb::coverShape));
                        for (const int asked : serve(other, total)) CHECK(had.insert(asked).second);
                    }
                    list.move(Move::Right);
                }
                go(list, Move::Left, 4);
                list.move(forward ? Move::Down : Move::Up);
            }
        }
    }
}

// It was asked for before the shape changed.
TEST(a_part_next_to_the_near_ones_is_taken_while_there_is_room) {
    GameList list = list_of(1000);
    go(list, Move::Down, 4);
    CHECK(is(list, 20, 15) && list.is_near(50));
    list.shape(rb::listShape);
    CHECK(list.is_near(50) && !list.is_near(75));
    list.put(50, part(50, 1000));
    CHECK(list.loaded(50) && list.wanted() == 25);
    list.shape(rb::coverShape);
    CHECK(list.loaded(50) && serve(list, 1000) == std::vector{25});

    GameList full = list_of(1000);
    go(full, Move::Down, 100);  // four are near
    serve(full, 1000);
    CHECK(!full.is_near(550) && !full.is_near(425) && parts_of(full, 1000).size() == 4);
    full.put(550, part(550, 1000));
    CHECK(!full.loaded(550) && parts_of(full, 1000).size() == 4);

    GameList end = list_of(30);
    CHECK(end.is_near(25) && !end.is_near(50));  // nothing is there
}

TEST(another_shape_before_the_first_part) {
    GameList list(true);
    list.shape(rb::listShape);
    CHECK(list.total() == -1 && is(list, 0, 0) && list.wanted() == 0 && list.letters_wanted());
    list.put(0, with_letters(0, 1000));
    list.shape(rb::coverShape);
    list.jump(true);
    CHECK(is(list, 12, 10));
}

// ---- With the order of the whole list

namespace {

std::vector<int> numbers(int from, int to) {
    std::vector<int> all;
    for (int i = from; i < to; ++i) all.push_back(i);
    return all;
}
Game a_game(int id) {
    Game game{};
    game.rom.id = id;
    return game;
}
GameList ordered(std::vector<int> ids, rb::GameShape shape = rb::listShape) {
    GameList list;
    list.shape(shape);
    list.order({std::move(ids)});
    return list;
}
// Gives all that is looked for in the copy, which has these, and marks the others.
int from_copy(GameList& list, const std::function<bool(int id)>& has, bool old = false) {
    int parts = 0;
    while (const auto wanted = list.wanted_from_copy()) {
        if (++parts > 9) break;
        std::vector<std::optional<Game>> games;
        GameList::Marks ask;
        for (size_t i = 0; i < wanted->ids.size(); ++i) {
            games.emplace_back();
            if (has(wanted->ids[i])) games.back() = a_game(wanted->ids[i]);
            ask[i] = old || !games.back();
        }
        list.put(*wanted, std::move(games), ask);
    }
    return parts;
}
bool all_here(int) { return true; }
int id_at(const GameList& list, int place) { return list.at(place) ? list.at(place)->rom.id : 0; }

}  // namespace

TEST(an_order_is_the_list) {
    GameList list = ordered(numbers(1, 101));
    CHECK(list.total() == 100 && list.ordered() && !list.loaded(0) && !list.wanted_from_server());
    CHECK(list.wanted_from_copy()->first == 0 && list.wanted_from_copy()->ids == numbers(1, 26));
    CHECK(from_copy(list, all_here) == 2 && id_at(list, 0) == 1 && id_at(list, 49) == 50 && !list.wanted_from_server());
    CHECK(ordered({}).total() == 0 && !ordered({}).wanted_from_copy());
    // The last part is a short one.
    GameList end = ordered(numbers(1, 28));
    end.page(true);
    from_copy(end, all_here);
    CHECK(id_at(end, 26) == 27 && !end.at(27));
}

TEST(what_the_copy_does_not_have) {
    GameList list = ordered(numbers(1, 101));
    from_copy(list, [](int id) { return id != 3 && id != 30; });
    CHECK(id_at(list, 0) == 1 && !list.loaded(2) && !list.at(2));
    auto wanted = list.wanted_from_server();
    CHECK(wanted && wanted->ids == std::vector{3});
    // Its order in the list doesn't matter, and the server can have lost it.
    list.put(*wanted, {a_game(3)}, {});
    CHECK(id_at(list, 2) == 3 && id_at(list, 1) == 2);
    wanted = list.wanted_from_server();
    CHECK(wanted && wanted->first == 25 && wanted->ids == std::vector{30});
    list.put(*wanted, {std::nullopt}, {});
    CHECK(list.loaded(29) && !list.at(29) && !list.wanted_from_server() && !list.wanted_from_copy());
}

TEST(perhaps_old_ones_are_shown_and_asked_for) {
    GameList list = ordered(numbers(1, 26));
    from_copy(list, [](int id) { return id != 3; }, true);
    CHECK(id_at(list, 0) == 1 && list.wanted_from_server()->ids == numbers(1, 26));
    list.forget_marks();
    CHECK(list.wanted_from_server()->ids == std::vector{3});
}

TEST(the_cursor_stays_on_its_game) {
    GameList list = ordered(numbers(1, 101));
    list.page(true);
    list.page(true);
    go(list, Move::Down, 2);
    from_copy(list, all_here);
    const int before = list.cursor(), above = list.cursor() - list.first(), id = id_at(list, before);
    // Ten new ones before it, and the third game is gone.
    std::vector<int> ids = numbers(201, 211);
    for (const int one : numbers(1, 101))
        if (one != 3) ids.push_back(one);
    const auto missing = list.missing_with({ids});
    CHECK(!missing.empty() && missing.size() <= 35);
    std::vector<Game> more;
    for (const int one : missing) more.push_back(a_game(one));
    list.order({ids, someLetters}, more);
    CHECK(list.cursor() == before + 9 && list.cursor() - list.first() == above && id_at(list, list.cursor()) == id && list.total() == 109);
    CHECK(!list.cursor_changed() && list.letters().size() == 4);
    for (int place = list.first(); place < list.first() + 7; ++place) CHECK(id_at(list, place) == ids[static_cast<size_t>(place)]);
    CHECK(list.missing_with({ids}).empty());
    // To the start of the list.
    list.order({{id, 901, 902}});
    CHECK(is(list, 0, 0) && id_at(list, 0) == id && !list.loaded(1) && list.wanted_from_copy()->ids.size() == 3);
}

TEST(the_game_at_the_cursor_is_gone) {
    GameList list = ordered(numbers(1, 101));
    go(list, Move::Down, 5);
    from_copy(list, all_here);
    std::vector<int> ids = numbers(1, 101);
    ids.erase(ids.begin() + 5);
    list.order({ids});
    CHECK(list.cursor() == 5 && id_at(list, 5) == 7 && list.cursor_changed());
    list.order({ids});
    CHECK(list.cursor_changed());  // not seen yet
    list.cursor_seen();
    list.order({ids});
    CHECK(!list.cursor_changed());
    list.order({{1, 2}});
    CHECK(list.cursor() == 1 && list.cursor_changed());
    list.order({});
    CHECK(list.total() == 0 && list.cursor() == 0 && !list.at(0));
}

TEST(games_for_another_order) {
    GameList list = ordered(numbers(1, 26));
    const auto old = *list.wanted_from_copy();
    std::vector<std::optional<Game>> games;
    for (const int id : old.ids) games.push_back(a_game(id));
    std::vector<int> ids = numbers(101, 126);
    ids[4] = 9;
    list.order({ids});
    list.put(old, games, {});
    CHECK(id_at(list, 4) == 9 && !list.loaded(0) && list.wanted_from_copy());  // only the one that is in both
    list.order({});
    list.put(old, games, {});
    CHECK(list.total() == 0);
}

TEST(rows_of_covers_keep_their_height) {
    GameList list = ordered(numbers(1, 201), {5, 15, 2});
    go(list, Move::Down, 6);
    go(list, Move::Right, 3);
    const int id = list.ids()[static_cast<size_t>(list.cursor())], rows = (list.cursor() - 3 - list.first()) / 5;
    std::vector<int> ids = numbers(301, 308);
    for (const int one : numbers(1, 201)) ids.push_back(one);
    list.order({ids});
    CHECK(list.ids()[static_cast<size_t>(list.cursor())] == id && list.first() % 5 == 0 && (list.cursor() - list.cursor() % 5 - list.first()) / 5 == rows);
}

TEST(a_new_order_without_memory) {
    for (int good = 0, done = 0; !done; ++good) {
        GameList list = ordered(numbers(1, 101));
        from_copy(list, all_here);
        go(list, Move::Down, 3);
        const rb::RomOrder order{numbers(50, 151)};
        const std::vector<Game> more = {a_game(120)};
        const ShortMemory memory(good);
        try {
            list.order(order, more);
            done = 1;
        } catch (const std::bad_alloc&) {
            CHECK(list.cursor() == 3 && id_at(list, 3) == 4 && list.total() == 100 && id_at(list, 40) == 41);
        }
    }
}

TEST_MAIN
