// Changes against a server whose library changes while it is read.
#include "../core/source/changes.hpp"
#include "app_tools.hpp"

#include <functional>
#include <random>

using rb::Api;
using rb::Changes;
using rb::Rom;

namespace {

std::string time_of(int second) {
    const auto two = [](int value) { return (value < 10 ? "0" : "") + std::to_string(value); };
    return "2026-01-02T" + two(second / 3600) + ":" + two(second / 60 % 60) + ":" + two(second % 60) + "+00:00";
}

struct Library {
    Site site;
    FakeHttp downloads;
    SiteHttp http{site, downloads};
    std::map<int, std::string> copy;  // the names, by the ids
    std::set<int> unread;
    int now = 20000, steps = 0;

    explicit Library(int games, int perSecond = 1) {
        for (int i = 0; i < games; ++i) site.games.push_back({.id = i + 1, .name = "a", .slug = "ps3", .files = {{i + 1, "a", 10}}, .changed = time_of(i / perSecond)});
    }
    Game& game(int id) { return *std::ranges::find(site.games, id, &Game::id); }
    // Now, by the server's clock.
    void change(int id) {
        game(id).name += "x";
        game(id).changed = time_of(now);
    }
    // One step. What it gave is in the copy.
    Api step(Changes& changes) {
        rb::Romm romm(http, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
        std::vector<Rom> roms;
        std::vector<int> cant;
        const Api api = changes.next(romm, 1, roms, cant);
        for (const Rom& rom : roms) copy[rom.id] = rom.name;
        for (const int id : cant) copy.erase(id), unread.insert(id);
        ++steps;
        return api;
    }
    bool finish(Changes& changes, int most = 2000) {
        for (int i = 0; i < most && !changes.done(); ++i)
            if (step(changes) != Api::Ok) return false;
        return changes.done();
    }
    // What the copy has wrong of the games that are there.
    std::string wrong() const {
        std::string ids;
        for (const Game& game : site.games) {
            const auto here = copy.find(game.id);
            if (site.monsters.contains(game.id) ? here != copy.end() : here == copy.end() || here->second != game.name) ids += std::to_string(game.id) + " ";
        }
        return ids;
    }
};

}  // namespace

TEST(all_games_and_then_only_the_changed_ones) {
    Library library(60);
    Changes all("");
    CHECK(all.left() == -1 && library.finish(all) && library.steps == 4 && library.wrong().empty() && all.left() == 0);
    const std::string since = all.since();
    CHECK(!since.empty());
    library.change(7);
    library.steps = 0;
    Changes later(since);
    CHECK(library.finish(later) && library.steps == 1 && library.wrong().empty() && later.since() != since);
    // The newest one was perhaps written in the second in which it was read. So the next time it is read once more.
    Changes third(later.since());
    CHECK(library.finish(third) && library.steps == 2 && third.since() != later.since());
    // Nothing: the last game is asked for and isn't given again.
    Changes none(third.since());
    rb::Romm romm(library.http, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
    std::vector<Rom> roms;
    std::vector<int> unread;
    CHECK(none.next(romm, 1, roms, unread) == Api::Ok && none.done() && roms.empty() && none.since() == third.since());
}

// One of the first page is changed again before the second page is asked for.
TEST(a_change_between_two_pages) {
    Library library(60);
    int pages = 0;
    library.site.afterPage = [&] {
        if (++pages == 1) library.change(3);
    };
    Changes all("");
    CHECK(library.finish(all) && library.wrong().empty());
    // The last one that was read is changed: its place has another game then.
    Library second(60);
    pages = 0;
    second.site.afterPage = [&] {
        if (++pages == 1) second.change(25);
    };
    Changes again("");
    CHECK(second.finish(again) && second.wrong().empty());
}

TEST(many_games_with_one_time) {
    for (const int games : {25, 26, 100, 260}) {
        Library library(games, 1000);
        Changes all("");
        CHECK(library.finish(all, games / 25 + 3) && library.wrong().empty());
        Changes second(all.since());
        CHECK(library.finish(second, games / 25 + 4));
        // They aren't read again, however many they are.
        library.steps = 0;
        library.change(1);
        Changes later(second.since());
        CHECK(library.finish(later) && library.steps <= 3 && library.wrong().empty());
        // With each page the next start goes on from there.
        Library other(games, 1000);
        std::string since = time_of(0);  // it was seen before
        int starts = 0;
        for (bool done = false; !done && starts < games; ++starts) {
            Changes one(since);
            CHECK(other.step(one) == Api::Ok);
            since = one.since();
            done = one.done();
        }
        CHECK(starts <= games / 24 + 3 && other.wrong().empty());
    }
}

// A scan or a delete changes many games of one time at once. Then the last game that was read isn't in its place any more.
TEST(the_place_is_found_with_one_question) {
    const auto start_with_all = [](Library& library) {
        for (Game& game : library.site.games) game.changed = time_of(9000);
        std::string since;
        for (int i = 0; i < 2; ++i) {
            Changes all(since);
            CHECK(library.finish(all));
            since = all.since();
        }
        return since;
    };
    const std::function<void(Library&)> changes[] = {
        [](Library& library) { for (int id = 1; id <= 1000; ++id) library.change(id); },
        [](Library& library) { for (int id = 401; id <= 1000; ++id) library.change(id); },
        [](Library& library) { std::erase_if(library.site.games, [](const Game& game) { return game.id > 400; }); },
        [](Library& library) { std::erase_if(library.site.games, [](const Game& game) { return game.id <= 600; }); },
        [](Library& library) { library.site.games.clear(); },
    };
    for (const auto& change : changes) {
        for (const int stepsOfAStart : {1, 1000}) {
            Library library(1000);
            std::string since = start_with_all(library);
            change(library);
            library.steps = 0;
            size_t most = 0;
            for (bool done = false; !done && library.steps < 100;) {
                Changes one(since);
                for (int i = 0; i < stepsOfAStart && !one.done() && library.steps < 100; ++i) {
                    const size_t before = library.site.asked.size();
                    CHECK(library.step(one) == Api::Ok);
                    most = std::max(most, library.site.asked.size() - before);
                }
                since = one.since();
                done = one.done();
            }
            CHECK(most <= 2 && library.steps <= 1000 / 24 + 5 && library.wrong().empty());
            // Once more, for those of a second that perhaps wasn't over, and then nothing is left of it.
            Changes second(since);
            CHECK(library.finish(second));
            library.steps = 0;
            Changes third(second.since());
            CHECK(library.finish(third) && library.steps == 1 && third.since() == second.since());
        }
    }
}

// Those of the same time move away while they are read.
TEST(games_with_one_time_that_change) {
    Library library(200, 1000);
    std::mt19937 random(1);
    int changes = 60;
    library.site.afterPage = [&] {
        for (int i = 0; i < 5 && changes > 0; ++i, --changes) library.change(static_cast<int>(random() % 200) + 1);
    };
    Changes all("");
    CHECK(library.finish(all) && library.wrong().empty());
}

// The server's times have whole seconds. In the second in which it was read another game can change, and is in front of the last one.
TEST(a_change_in_the_same_second) {
    for (const bool rested : {false, true}) {
        Library library(60);
        library.change(40);
        Changes first("");
        CHECK(library.finish(first) && library.wrong().empty());
        library.change(30);
        CHECK(library.wrong() == "30 ");
        Changes soon(first.since(), rested);
        CHECK(library.finish(soon) && library.wrong().empty());
        // Not yet, when that was in the same second again.
        library.change(20);
        Changes later(soon.since());
        CHECK(library.finish(later) && library.wrong() == (rested ? "20 " : ""));
    }
}

TEST(games_that_can_not_be_read) {
    for (const std::set<int>& bad : {std::set{1}, std::set{60}, std::set{25, 26}, std::set{58, 59, 60}, std::set{1, 2, 3, 30, 31, 60}}) {
        for (const int perSecond : {1, 1000}) {
            Library library(60, perSecond);
            library.site.monsters = bad;
            Changes all("");
            CHECK(library.finish(all, 100) && library.wrong().empty() && library.unread == bad);
            Changes later(all.since());
            library.change(30);
            CHECK(library.finish(later, 40) && library.wrong().empty());
        }
    }
    // A game is only passed when it is surely that one.
    Library library(60);
    library.site.replies["&order_by=updated_at"] = {200, "<html></html>"};
    Changes all("");
    Api api = Api::Ok;
    for (int i = 0; i < 10 && api == Api::Ok; ++i) api = library.step(all);
    CHECK(api == Api::BadReply && library.unread.empty() && !all.done());
    library.site.replies.clear();
    CHECK(library.finish(all) && library.wrong().empty());
}

TEST(failures_change_nothing) {
    Library library(60);
    Changes all("");
    CHECK(library.step(all) == Api::Ok);
    CHECK(library.step(all) == Api::Ok);
    const std::string since = all.since();
    library.site.nets[origin] = rb::Net::Offline;
    CHECK(library.step(all) == Api::Offline && all.since() == since && !all.done());
    library.site.nets.clear();
    library.site.noMemoryFor = "/api/roms?";
    Api api = Api::Ok;
    for (int i = 0; i < 10 && api == Api::Ok; ++i) api = library.step(all);
    CHECK(api == Api::NoMemory && all.since() == since);
    library.site.noMemoryFor.clear();
    CHECK(library.finish(all) && library.wrong().empty());
}

TEST(a_text_that_is_no_place) {
    CHECK(Changes("").since().empty() && Changes("-").since().empty() && Changes("yesterday|3|x|4").since().empty());
    const std::string time = time_of(5), start = Changes(time).since();
    CHECK(Changes(start).since() == start && Changes(time + "|0|" + time + "|7").since() == start && Changes(time + "|3|x|7").since() == start);
    for (const std::string& place : {time + "|3|" + time + "|7", time + "|3|" + time + "|7|" + time_of(9), "|3|" + time + "|7", "|0||0|" + time})
        CHECK(Changes(place).since() == place);
    // One that is wrong costs pages, and no game.
    for (const char* at : {"1", "9", "4000"}) {
        Library library(60);
        for (int id = 1; id <= 60; ++id) library.copy[id] = id <= 6 ? "a" : "old";
        Changes changes(time_of(0) + "|" + at + "|" + time + "|6");
        CHECK(library.finish(changes, 400) && library.wrong().empty());
    }
}

// Games are changed, added and deleted at any time, and the app is started again at any time.
TEST(whatever_happens_meanwhile) {
    for (unsigned seed = 1; seed <= 150; ++seed) {
        std::mt19937 random(seed);
        const auto one_of = [&](int count) { return static_cast<int>(random() % static_cast<unsigned>(count)); };
        Library library(20 + one_of(150), 1 + one_of(80));
        for (int i = one_of(4); i > 0; --i) library.site.monsters.insert(1 + one_of(170));
        int left = 80;
        library.site.afterPage = [&] {
            library.now += one_of(3) / 2;
            for (int i = one_of(6); i > 0 && left > 0; --i, --left) {
                auto& games = library.site.games;
                const size_t which = static_cast<size_t>(one_of(static_cast<int>(games.size())));
                const int what = one_of(10);
                if (what == 0) games.erase(games.begin() + static_cast<std::ptrdiff_t>(which));
                else if (what == 1) games.push_back({.id = 1000 + left, .name = "new", .slug = "ps3", .files = {}, .changed = time_of(library.now)});
                else library.change(games[which].id);
            }
        };
        std::string since;
        int seen = 0;
        bool done = false;
        for (int starts = 0; starts < 300 && !done; ++starts) {
            library.now += one_of(3) == 0 ? 3 : 0;
            Changes changes(since, library.now >= seen + 3);
            for (int i = 1 + one_of(library.site.monsters.empty() ? 6 : 60); i > 0 && !changes.done(); --i) {
                CHECK(library.step(changes) == Api::Ok);
                since = changes.since();
                seen = library.now;
            }
            done = changes.done();
        }
        library.site.afterPage = {};
        Changes rest(since);
        CHECK(done && library.finish(rest, 200) && library.wrong().empty());
    }
}

// Next to a game that can't be read only its id tells its place. It can be in the same place again after it was changed, with others
// that were changed behind it.
TEST(a_changed_game_that_can_not_be_read) {
    constexpr unsigned runs = 1000;
    unsigned wrong = 0;
    for (unsigned seed = 1; seed <= runs; ++seed) {
        std::mt19937 random(seed);
        const auto one_of = [&](int count) { return static_cast<int>(random() % static_cast<unsigned>(count)); };
        const int count = 3 + one_of(4);
        Library library(count);
        library.site.monsters = {1 + one_of(count)};
        Changes all("");
        int left = 6;
        for (int i = 0; i < 300 && !all.done(); ++i) {
            CHECK(library.step(all) == Api::Ok);
            for (; left > 0 && one_of(3) == 0; --left) library.now += 5, library.change(1 + one_of(count));
        }
        Changes rest(all.since());
        CHECK(all.done() && library.finish(rest, 200));
        if (!library.wrong().empty() && ++wrong == 1) std::printf("  seed %u: %s\n", seed, library.wrong().c_str());
    }
    std::printf("  wrong in %u of %u\n", wrong, runs);
    CHECK(wrong == 0);
}

TEST_MAIN
