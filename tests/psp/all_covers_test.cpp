// The way through all covers of the library, without a server.
#include "check.hpp"
#include "../../core/source/all_covers.hpp"

using rb::AllCovers;
using Stage = AllCovers::Stage;
using Failure = AllCovers::Failure;

namespace {

std::vector<std::string> names(int from, int count) {
    std::vector<std::string> all;
    for (int i = 0; i < count; ++i) all.push_back("cover " + std::to_string(from + i));
    return all;
}
// Two consoles with 30 and 2 games, of which 5 and 0 are saved.
AllCovers counted() {
    AllCovers all;
    all.start({{4, 30}, {9, 2}});
    CHECK(all.stage() == Stage::Counting && all.going() && all.to_count(0) == 4);
    all.counted(5);
    CHECK(all.to_count(0) == 9);
    all.counted(0);
    CHECK(all.stage() == Stage::Counted && !all.going() && !all.to_count(0) && all.left() == 27);
    return all;
}
AllCovers loading() {
    AllCovers all = counted();
    CHECK(!all.wanted_page(0) && !all.wanted_cover(0));
    all.go();
    CHECK(all.going());
    return all;
}

}  // namespace

TEST(through_all_consoles) {
    AllCovers all = loading();
    auto page = all.wanted_page(0);
    CHECK(page && page->platform == 4 && page->first == 0);
    all.page_came(30, names(0, 19), 1);  // five are saved
    CHECK(!all.wanted_page(0) && all.left() == 26);
    for (int i = 0; i < 19; ++i) {
        CHECK(*all.wanted_cover(0) == "cover " + std::to_string(i));
        i % 2 ? all.cover_came() : all.cover_missing();
    }
    page = all.wanted_page(0);
    CHECK(page && page->platform == 4 && page->first == 25 && all.left() == 7);
    all.page_came(30, names(30, 4), 0);
    CHECK(all.left() == 6);  // the count was one too high
    for (int i = 0; i < 4; ++i) all.cover_came();
    page = all.wanted_page(0);
    CHECK(page && page->platform == 9 && page->first == 0 && all.left() == 2);
    all.page_came(2, {}, 2);
    CHECK(all.stage() == Stage::Done && all.left() == 0 && !all.going() && !all.wanted_page(0) && !all.wanted_cover(0));
}

TEST(a_count_that_fails) {
    AllCovers all;
    all.start({{4, 30}, {9, 2}});
    all.count_failed(100);
    CHECK(all.going() && !all.to_count(129) && all.to_count(130) == 4);
    all.counted(5);
    CHECK(all.to_count(130) == 9);
    for (const uint64_t now : {200, 230, 350}) {
        CHECK(all.to_count(now) == 9);
        all.count_failed(now);
    }
    CHECK(all.stage() == Stage::NoSaving && !all.going() && !all.to_count(1000));
}

TEST(a_library_that_changes) {
    AllCovers all = loading();
    all.page_came(0, {}, 0);  // its games are gone
    CHECK(all.wanted_page(0)->platform == 9);
    all.page_came(60, names(0, 25), 0);  // and here are more than were counted
    CHECK(all.left() == 60 && all.total() == 60);
    for (int i = 0; i < 25; ++i) all.cover_came();
    CHECK(all.wanted_page(0)->first == 25 && all.left() == 35 && all.going());
}

// ---- How far it is

TEST(what_was_saved_counts) {
    AllCovers all = loading();
    CHECK(all.total() == 32 && all.left() == 27 && all.came() == 0);
    all.page_came(30, names(0, 23), 2);
    CHECK(all.total() == 32 && all.left() == 25 && all.came() == 2);
    all.cover_came();
    all.cover_missing();
    CHECK(all.left() == 23 && all.came() == 4);
    CHECK(all.without() == (std::map<int, size_t>{{4, 3}, {9, 0}}));
}

// With what is saved and what is known to have no cover, it goes on where it was.
TEST(the_same_after_a_restart) {
    AllCovers all;
    all.start({{4, 100}});
    all.counted(0);
    all.go();
    for (int page = 0; page < 2; ++page) {
        all.page_came(100, names(page * 25, 15), 10);
        for (int i = 0; i < 15; ++i) all.cover_came();
    }
    CHECK(all.left() == 50 && all.came() == 50 && !all.skips());
    AllCovers next;
    next.start({{4, 100, all.without().at(4)}});
    next.counted(30);
    next.go();
    CHECK(next.left() == 50 && next.total() == 100);
    for (int page = 0; page < 2; ++page) {
        next.page_came(100, {}, 10);
        CHECK(next.left() == 50 && next.skips() && next.came() == 0);
    }
    next.page_came(100, names(50, 20), 5);
    CHECK(next.left() == 45 && !next.skips() && next.came() == 5 && next.without().at(4) == 25);
}

// Those of the games that are gone are still on the stick.
TEST(more_is_saved_than_there_are_games) {
    AllCovers all;
    all.start({{4, 30}, {9, 2}});
    all.counted(100);
    all.counted(0);
    all.go();
    CHECK(all.left() == 2);
    all.page_came(30, names(0, 25), 0);
    CHECK(all.left() == 27);
    all.cover_came();
    CHECK(all.left() == 26);
}

TEST(the_lists_come_by_the_page) {
    AllCovers all;
    all.start({{4, 60}});
    all.counted(25);
    all.go();
    all.page_came(60, {}, 0, 0);  // these are the saved ones
    CHECK(all.left() == 35 && all.skips() && all.came() == 0);
    all.page_came(60, {}, 0, 25);
    CHECK(all.left() == 10 && !all.skips() && all.came() == 25 && all.without().at(4) == 0);
    all.page_came(60, {}, 0, 10);
    CHECK(all.stage() == Stage::Done && all.left() == 0 && all.total() == 60);
}

TEST(a_console_that_was_looked_through_counts_as_found) {
    AllCovers all;
    all.start({{4, 30, 20}, {9, 2}});
    all.counted(10);
    all.counted(0);
    all.go();
    CHECK(all.left() == 2);
    all.page_came(30, {}, 3);
    CHECK(all.without().at(4) == 20);  // the rest of it can still have them
    all.page_came(30, names(0, 5), 0);
    CHECK(all.left() == 7 && all.without().at(4) == 3);  // they have covers now
}

TEST(nothing_to_do) {
    AllCovers all;
    CHECK(all.stage() == Stage::Off && all.left() == 0 && !all.to_count(0));
    all.go();
    CHECK(all.stage() == Stage::Off);
    all.start({});
    CHECK(all.stage() == Stage::Counted);
    all.go();
    CHECK(all.stage() == Stage::Done);
}

TEST(it_gives_up_after_three_rounds) {
    AllCovers all = loading();
    all.page_came(30, names(0, 25), 0);
    uint64_t now = 100;
    for (const uint64_t pause : {30, 120}) {
        for (int i = 0; i < 3; ++i) {
            CHECK(all.wanted_cover(now));
            all.cover_failed(Failure::Server, now);
        }
        CHECK(!all.wanted_cover(now) && all.pauses_at(now + pause - 1) && !all.pauses_at(now + pause) && all.going());
        now += pause;
    }
    CHECK(*all.wanted_cover(now) == "cover 6");  // others were asked for
    for (int i = 0; i < 3; ++i) all.cover_failed(Failure::Server, now);
    CHECK(all.stage() == Stage::NoServer && !all.going() && all.left() == 27);
    // The network comes back: on where it was.
    all.network_back();
    CHECK(all.going() && *all.wanted_cover(now) == "cover 9");
    // One that comes makes all of it count anew.
    for (int i = 0; i < 20; ++i) {
        for (int one = 0; one < 2; ++one) all.cover_failed(Failure::Server, now);
        all.cover_came();
        CHECK(all.going() && all.wanted_cover(now));
    }
}

TEST(a_page_that_fails) {
    AllCovers all = loading();
    all.page_failed(Failure::Server, 100);
    CHECK(!all.wanted_page(129) && all.wanted_page(130));
    all.network_back();
    CHECK(all.wanted_page(101)->first == 0);
    for (int i = 0; i < 3; ++i) all.page_failed(Failure::Server, 1000 + 200 * static_cast<uint64_t>(i));
    CHECK(all.stage() == Stage::NoServer);
}

// Failures only count when nothing good comes between them.
TEST(failures_far_apart) {
    AllCovers all = loading();
    for (int i = 0; i < 9; ++i) {
        all.page_failed(Failure::Server, 1000 + 200 * static_cast<uint64_t>(i));
        CHECK(all.going());
        all.step_came();
    }
    for (int i = 0; i < 3; ++i) all.page_failed(Failure::Server, 9000 + 200 * static_cast<uint64_t>(i));
    CHECK(all.stage() == Stage::NoServer);
}

// The server always fails for this one. It must not hold up the others.
TEST(one_cover_that_always_fails) {
    AllCovers all = loading();
    all.page_came(30, names(0, 3), 0);
    uint64_t now = 0;
    int asked = 0;
    while (const std::string* name = all.wanted_cover(now += 200)) {
        if (*name != "cover 0") all.cover_came();
        else all.cover_failed(Failure::Own, now), ++asked;
    }
    CHECK(asked == 3 && all.going() && all.wanted_page(now)->first == 25);
    CHECK(all.came() == 2);  // the rate is of those that came
}

TEST(when_nothing_can_be_saved) {
    AllCovers all = loading();
    all.page_came(30, names(0, 25), 0);
    // Each round is one cover: more of them would be loaded for nothing.
    for (int i = 0; i < 3; ++i) all.cover_failed(Failure::Saving, 1000 * static_cast<uint64_t>(i));
    CHECK(all.stage() == Stage::NoSaving);
    all.network_back();
    CHECK(all.stage() == Stage::NoSaving);
    all = loading();
    all.page_came(30, names(0, 25), 0);
    all.no_room();
    CHECK(all.stage() == Stage::NoRoom && !all.going() && all.left() == 27);
}

TEST(stopped_and_started_again) {
    AllCovers all = loading();
    all.page_came(30, names(0, 25), 0);
    const int run = all.run();
    all.stop();
    CHECK(all.run() != run && all.stage() == Stage::Off && !all.wanted_cover(0) && all.left() == 0);
    all.start({{4, 30}});
    CHECK(all.to_count(0) == 4);
    all.counted(100);  // more than the server has now
    CHECK(all.left() == 0 && all.stage() == Stage::Counted);
}

TEST_MAIN
