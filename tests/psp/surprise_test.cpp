// "Surprise me": the row in the list, and which game it takes.
#include "../../core/source/surprise.hpp"
#include "../check.hpp"

#include <algorithm>
#include <map>

using rb::Surprise;
using Ids = std::vector<int>;

TEST(the_row_is_there_from_two_games_on) {
    for (const Ids& ids : {Ids{}, Ids{7}}) {
        rb::RomOrder order{.ids = ids, .letters = {{'A', 0}}};
        Surprise::add_row(order);
        CHECK(order.ids == ids && order.letters == std::vector<rb::Letter>({{'A', 0}}));
    }
    rb::RomOrder order{.ids = {7, -4, 9}, .letters = {{'A', 0}, {'K', 2}}};
    Surprise::add_row(order);
    CHECK(order.ids == Ids({rb::surpriseId, 7, -4, 9}) && order.letters == std::vector<rb::Letter>({{'A', 1}, {'K', 3}}));
}

TEST(each_game_has_its_turn_and_none_twice_in_a_row) {
    Surprise surprise({1, 2, 3});
    const Ids ids = {rb::surpriseId, 7, -4, 9, 12};
    std::map<int, int> counts;
    int last = 0;
    for (int i = 0; i < 4000; ++i) {
        const int id = surprise.pick(ids);
        CHECK(id != last && id != rb::surpriseId && std::ranges::contains(ids, id));
        surprise.opened(id);
        ++counts[last = id];
    }
    for (const int id : {7, -4, 9, 12}) CHECK(counts[id] > 850 && counts[id] < 1150);
}

TEST(also_when_the_list_is_another_one) {
    Surprise surprise({5});
    for (int i = 0; i < 50; ++i) {
        const int id = surprise.pick({rb::surpriseId, 1, 2, 3});
        surprise.opened(id);
        const Ids other = {rb::surpriseId, id, 8};
        CHECK(surprise.pick(other) == 8);
    }
    CHECK(surprise.pick({3}) == 3 && surprise.pick({3}) == 3);  // the only one
    CHECK(surprise.pick({}) == 0 && surprise.pick({rb::surpriseId}) == 0);
}

TEST(another_start_begins_with_another_game) {
    Ids ids;
    for (int i = 1; i <= 50; ++i) ids.push_back(i);
    std::map<int, int> first;
    for (uint8_t start = 0; start < 100; ++start) ++first[Surprise({start, 9}).pick(ids)];
    CHECK(first.size() > 30);
}

TEST_MAIN
