#include "../core/source/saved_lists.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/console.hpp"
#include "short_memory.hpp"

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

using rb::Rom;
using rb::RomOrder;
using rb::SavedLists;
using rb::Sort;
using Result = SavedLists::Result;

namespace {

const std::string home = "https://romm.example.com:443", other = "https://other.example.com:443", folder = "/drive/lists";

// As long as a game of a server is.
Rom game(int id, int version = 1, int files = 1) {
    const std::string number = std::to_string(id), time = "2026-01-02T03:04:0" + std::to_string(version) + "+00:00";
    Rom rom{id, "Game with a name " + number + " ü", "psp", "/assets/romm/resources/roms/10/" + number + "/cover/small.png?ts=" + time, {},
            "PlayStation Portable", "Game with a name " + number + ".iso", "psp", time};
    for (int i = 0; i < files; ++i)
        rom.files.push_back({id * 1000 + i, "Game with a name " + number + ".iso", i > 0 ? "dlc" : "", "game", (5ull << 30) + static_cast<uint64_t>(id), time,
                             std::string(40, 'a'), std::string(32, 'b'), i % 2 == 1});
    return rom;
}
std::vector<Rom> games(int from, int to, int version = 1) {
    std::vector<Rom> all;
    for (int i = from; i < to; ++i) all.push_back(game(i, version));
    return all;
}
bool same(const std::optional<Rom>& a, const Rom& b) {
    return a && a->id == b.id && a->name == b.name && a->platformSlug == b.platformSlug && a->cover == b.cover && a->console == b.console &&
           a->fsName == b.fsName && a->consoleFolder == b.consoleFolder && a->updatedAt == b.updatedAt &&
           std::ranges::equal(a->files, b.files, [](const rb::RomFile& x, const rb::RomFile& y) {
               return x.id == y.id && x.name == y.name && x.folder == y.folder && x.category == y.category && x.size == y.size &&
                      x.updatedAt == y.updatedAt && x.sha1 == y.sha1 && x.md5 == y.md5 && x.missing == y.missing && !x.leftOut && x.discId.empty();
           });
}
const std::vector<rb::Platform> consoles = {{10, "psp", "PlayStation Portable", 3, "psp"}, {2, "snes", "Süper", 1, "super nes"}};
const RomOrder order = {{14, 2, 30, 2147483647}, {{'#', 0}, {'A', 2}}};

bool same(const std::vector<rb::Platform>& a, const std::vector<rb::Platform>& b) {
    return std::ranges::equal(a, b, [](const auto& x, const auto& y) {
        return x.id == y.id && x.slug == y.slug && x.name == y.name && x.romCount == y.romCount && x.folder == y.folder;
    });
}

struct Lists {
    MemoryFiles files;
    uint64_t clock = 1000;
    std::unique_ptr<SavedLists> lists;

    Lists() { start(); }
    void start(uint32_t longest = SavedLists::longestRecord) {
        lists = std::make_unique<SavedLists>(files, folder, [this] { return clock; }, longest);
    }
    void read(const std::string& origin = home) {
        while (lists->read_on(origin, 10)) {}
    }
    Result save(const std::vector<Rom>& roms, const std::string& since = {}, const std::string& origin = home) {
        read(origin);
        return lists->save_games(origin, 10, roms, since);
    }
    bool holds(const Rom& rom, const std::string& origin = home) {
        read(origin);
        return same(lists->games(origin, 10, {rom.id})[0], rom);
    }
    std::string since() {
        read();
        return lists->since(home, 10);
    }
    std::string path(const std::string& ending) const {
        for (const auto& [path, file] : files.files)
            if (path.ends_with(ending)) return path;
        return "none";
    }
};

}  // namespace

TEST(what_is_saved_comes_back) {
    Lists drive;
    std::vector<rb::Platform> found;
    RomOrder one;
    CHECK(!drive.lists->consoles(home, found) && !drive.lists->order(home, 10, Sort::Added, one) && drive.since().empty());
    CHECK(drive.lists->save_consoles(home, consoles) == Result::Ok);
    for (const Sort sort : rb::allSorts) CHECK(drive.lists->save_order(home, 10, sort, {{static_cast<int>(sort) + 1, 9}}) == Result::Ok);
    CHECK(drive.lists->has_all_orders(home, 10) && !drive.lists->has_all_orders(home, 2));
    CHECK(drive.lists->save_order(home, 2, Sort::NameUp, order) == Result::Ok && drive.lists->save_order(home, 3, Sort::NameUp, {}) == Result::Ok);
    const Rom many = game(7, 1, 5), none = game(8, 1, 0), empty = {9, "", "", "", {}};
    CHECK(drive.save({many, none, empty}, "2026-01-02T03:04:05+00:00") == Result::Ok);
    for (int i = 0; i < 2; ++i, drive.start()) {
        CHECK(drive.lists->consoles(home, found) && same(found, consoles));
        for (const Sort sort : rb::allSorts) CHECK(drive.lists->order(home, 10, sort, one) && one == RomOrder{{static_cast<int>(sort) + 1, 9}});
        CHECK(drive.lists->order(home, 2, Sort::NameUp, one) && one == order);
        CHECK(drive.lists->order(home, 3, Sort::NameUp, one) && one == RomOrder{});  // no games
        CHECK(drive.holds(many) && drive.holds(none) && drive.holds(empty) && drive.lists->count(home, 10) == 3);
        CHECK(drive.since() == "2026-01-02T03:04:05+00:00" && drive.lists->since(home, 2).empty());
        const auto some = drive.lists->games(home, 10, {8, 100, 7});
        CHECK(same(some[0], none) && !some[1] && same(some[2], many) && drive.lists->holds(home, 10, 7) && !drive.lists->holds(home, 10, 100));
    }
}

TEST(the_same_writes_nothing) {
    Lists drive;
    drive.lists->save_consoles(home, consoles);
    drive.lists->save_order(home, 10, Sort::NameUp, order);
    drive.save(games(1, 26), "2026");
    int writes = 0;
    drive.files.before = [&](std::string_view name, const std::string&) { writes += name != "read" && name != "size" && name != "free_bytes" && name != "list"; };
    for (int i = 0; i < 2; ++i, drive.start()) {
        CHECK(drive.lists->save_consoles(home, consoles) == Result::Ok && drive.lists->save_order(home, 10, Sort::NameUp, order) == Result::Ok);
        CHECK(drive.save(games(1, 26), "2026") == Result::Ok && drive.save({}) == Result::Ok && writes == 0);
    }
    RomOrder changed = order, one;
    std::swap(changed.ids[1], changed.ids[2]);
    CHECK(drive.lists->save_order(home, 10, Sort::NameUp, changed) == Result::Ok && writes == 1);
    CHECK(drive.lists->order(home, 10, Sort::NameUp, one) && one == changed);
}

TEST(a_changed_game) {
    Lists drive;
    drive.save(games(1, 26), "a");
    CHECK(drive.save({game(3, 2)}, "b") == Result::Ok);
    for (int i = 0; i < 2; ++i, drive.start()) CHECK(drive.holds(game(3, 2)) && drive.holds(game(4)) && drive.since() == "b" && drive.lists->count(home, 10) == 25);
}

TEST(a_very_long_game) {
    Lists drive;
    const Rom longest = game(1, 2, 1000);
    drive.save({game(1), game(2)}, "a");
    CHECK(drive.save({longest, game(3)}, "b") == Result::Ok);
    for (int i = 0; i < 2; ++i, drive.start()) {
        drive.read();
        CHECK(!drive.lists->games(home, 10, {1})[0] && drive.lists->holds(home, 10, 1) && drive.holds(game(2)) && drive.holds(game(3)));
    }
    // The limit can be another one.
    Lists small;
    small.start(300);
    small.save({game(1)});
    CHECK(!small.holds(game(1)) && small.lists->holds(home, 10, 1));
}

TEST(each_server_has_its_own) {
    Lists drive;
    drive.lists->save_consoles(home, consoles);
    drive.save(games(1, 5));
    const auto before = drive.files.files.size();
    std::vector<rb::Platform> found;
    CHECK(!drive.lists->consoles(other, found) && !drive.holds(game(1), other) && drive.files.files.size() == before);
    const std::string place = drive.path("consoles").substr(0, drive.path("consoles").rfind('/'));
    drive.lists->save_consoles(other, {});
    drive.lists->save_order(other, 10, Sort::Rated, order);
    drive.save({game(1, 2)}, "", other);
    drive.lists->save_icon(other, "psp", "a picture");
    CHECK(drive.lists->consoles(other, found) && found.empty() && drive.holds(game(1, 2), other) && drive.holds(game(1)));
    // What an interrupted write_atomic leaves goes too.
    drive.files.write_atomic(place + "/consoles.tmp", "x");
    drive.files.write_atomic(place + "/10-rated.order.new", "x");
    CHECK(drive.lists->remove_server(home, [] { return true; }) && drive.lists->consoles(other, found) && drive.holds(game(1, 2), other));
    CHECK(!drive.lists->consoles(home, found) && !drive.holds(game(1)));
    for (const auto& [path, file] : drive.files.files) CHECK(!path.starts_with(place));
    CHECK(drive.lists->remove_all([] { return true; }) && drive.files.files.empty() && drive.lists->used() == 0);
}

TEST(no_file_tells_whose_it_is) {
    Lists drive;
    drive.lists->save_consoles(home, consoles);
    drive.lists->save_order(home, 10, Sort::NameUp, order);
    drive.save(games(1, 5), "2026");
    for (const auto& [path, file] : drive.files.files)
        CHECK(path.find("example") == path.npos && file.data.find("example.com") == std::string::npos && file.data.find("https") == std::string::npos);
}

TEST(what_they_take_is_counted) {
    Lists drive;
    drive.lists->save_consoles(home, consoles);
    drive.save(games(1, 50));
    drive.lists->save_order(home, 10, Sort::NameUp, order);
    drive.lists->save_order(home, 10, Sort::NameUp, {{1}});
    uint64_t bytes = 0;
    for (const auto& [path, file] : drive.files.files) bytes += file.data.size();
    CHECK(drive.lists->used() == bytes);
    drive.start();
    CHECK(drive.lists->count_used() && drive.lists->used() == bytes);
}

// ---- Damage

TEST(a_cut_or_changed_list_is_no_list) {
    Lists drive;
    drive.lists->save_consoles(home, consoles);
    drive.lists->save_order(home, 10, Sort::NameUp, order);
    std::vector<rb::Platform> found;
    RomOrder one;
    for (const std::string& path : {drive.path("consoles"), drive.path(".order")}) {
        const std::string good = drive.files.files.at(path).data;
        const auto is_there = [&] { return path.ends_with("consoles") ? drive.lists->consoles(home, found) : drive.lists->order(home, 10, Sort::NameUp, one); };
        CHECK(is_there());
        for (size_t size = 0; size < good.size(); ++size) {
            drive.files.files.at(path).data = good.substr(0, size);
            CHECK(!is_there() && (path.ends_with("consoles") ? found.empty() : one.ids.empty()));
        }
        for (size_t at = 0; at < good.size(); ++at) {
            drive.files.files.at(path).data = good;
            drive.files.files.at(path).data[at] ^= 0x41;
            CHECK(!is_there());
        }
        // The next one takes its place, also when that has the same length.
        CHECK(drive.lists->save_consoles(home, consoles) == Result::Ok && drive.lists->save_order(home, 10, Sort::NameUp, order) == Result::Ok);
        CHECK(is_there() && drive.files.files.at(path).data == good);
    }
}

TEST(a_changed_byte_costs_one_game) {
    Lists drive;
    drive.save(games(1, 6), "a");
    const std::string path = drive.path(".games"), good = drive.files.files.at(path).data;
    for (size_t at = 512; at < good.size(); at += 37) {
        drive.files.files.at(path).data = good;
        drive.files.files.at(path).data[at] ^= 0x10;
        drive.start();
        int missing = 0;
        for (int id = 1; id < 6; ++id) missing += !drive.holds(game(id));
        CHECK(missing <= 1);
        // Whoever trusts `since` doesn't miss a change.
        if (missing > 0 && !drive.since().empty()) CHECK(drive.lists->count(home, 10) == 4);
    }
}

// The game's older record is still there when its newer one is damaged.
TEST(a_hidden_change_is_noticed) {
    Lists drive;
    drive.save({game(1), game(2)}, "a");
    drive.save({game(1, 2)}, "b");
    const std::string path = drive.path(".games");
    std::string& data = drive.files.files.at(path).data;
    data[data.size() - 1024 + 10] ^= 1;  // the head of the newer one, before "b"
    drive.start();
    CHECK(drive.holds(game(1)) && drive.since().empty());
}

// What was lost can be a change that `since` has behind it. So it doesn't count, not at any later start either, until all games were
// read again. After that it does.
TEST(damage_is_noted_and_mended_once) {
    // 3 parts and more. The newer record of game 1 is in the second one, and `since` in the last.
    const auto filled = [] {
        Lists drive;
        drive.save({game(1), game(2)}, "a");
        for (int i = 10; i < 400; i += 10) {
            std::vector<Rom> some;
            for (int j = i; j < i + 10; ++j) some.push_back(game(j, 1, 100));
            if (i == 200) some.push_back(game(1, 2));
            drive.save(some, i == 390 ? "z" : "");
        }
        return drive.files;
    };
    const MemoryFiles good = filled();
    const auto start_of_part = [](MemoryFiles& files) {
        for (auto& [path, file] : files.files)
            if (path.ends_with("10-2.games")) file.data[3] ^= 1;
    };
    // The heads of its first records and of its list.
    const auto middle_of_part = [](MemoryFiles& files) {
        for (auto& [path, file] : files.files) {
            if (!path.ends_with("10-2.games")) continue;
            for (size_t at = 512; at < file.data.size(); at += 512)
                if (file.data.compare(at, 4, "RBGM") == 0 && (at < 60000 || file.data[at + 4] == 4)) file.data[at] ^= 1;
        }
    };
    for (const std::function<void(MemoryFiles&)>& damage : {std::function<void(MemoryFiles&)>(start_of_part), std::function<void(MemoryFiles&)>(middle_of_part)}) {
        Lists drive;
        drive.files = good;
        damage(drive.files);
        // Another start before anyone has asked for the lists, as when only covers are looked at.
        for (int i = 0; i < 3; ++i) {
            drive.start();
            while (drive.lists->remove_old()) {}
            CHECK(drive.since().empty() && drive.holds(game(2)));
        }
        CHECK(drive.save({game(3)}, "y") == Result::Ok && drive.since().empty() && drive.holds(game(3)));  // too early
        drive.start();
        CHECK(drive.since().empty() && drive.holds(game(3)));
        CHECK(drive.lists->mend(home, 10) == Result::Ok && drive.since().empty());
        drive.start();
        CHECK(drive.since().empty() && drive.holds(game(2)) && drive.holds(game(395, 1, 100)));
        // The first page of all games, read again.
        CHECK(drive.save({game(1, 2)}, "b") == Result::Ok && drive.since() == "b");
        for (int i = 0; i < 2; ++i) {
            drive.start();
            CHECK(drive.since() == "b" && drive.holds(game(1, 2)) && drive.holds(game(395, 1, 100)));
            const int calls = drive.files.calls;
            CHECK(drive.lists->mend(home, 10) == Result::Ok && drive.files.calls == calls);
        }
    }
}

// One that only can't be read now isn't damaged. It stays, and what was in it is read again once, not at each start.
TEST(a_part_that_can_not_be_read_for_a_while) {
    Lists drive;
    drive.save({game(1), game(2)}, "a");
    for (int i = 10; i < 400; i += 10) {
        std::vector<Rom> some;
        for (int j = i; j < i + 10; ++j) some.push_back(game(j, 1, 100));
        if (i == 200) some.push_back(game(1, 2));
        drive.save(some, i == 390 ? "z" : "");
    }
    std::string away;  // the end of the file's name
    drive.files.before = [&](std::string_view, const std::string& path) {
        if (!away.empty() && path.ends_with(away)) drive.files.failAt = drive.files.calls + 1;
    };
    const auto parts = [&] { return std::ranges::count_if(drive.files.files, [](const auto& file) { return file.first.ends_with(".games"); }); };
    const auto all = parts();
    CHECK(all >= 3 && drive.since() == "z");
    away = "10-2.games";
    drive.start();
    CHECK(drive.since().empty() && drive.holds(game(1)));  // the older one
    CHECK(drive.save({game(3)}, "y") == Result::Ok && drive.since().empty());  // too early
    CHECK(drive.lists->mend(home, 10) == Result::Ok && drive.since().empty() && parts() == all);
    // All games are read again.
    CHECK(drive.save({game(1, 2)}, "b") == Result::Ok && drive.since() == "b");
    for (int i = 0; i < 3; ++i) {
        drive.start();
        CHECK(drive.since() == "b" && drive.holds(game(1, 2)));
        const int calls = drive.files.calls;
        CHECK(drive.lists->mend(home, 10) == Result::Ok && drive.files.calls <= calls + 1);
    }
    CHECK(drive.save({game(4)}, "c") == Result::Ok);
    drive.start();
    CHECK(drive.since() == "c" && drive.holds(game(4)));
    // Another one: that is a new gap.
    away = "10-1.games";
    drive.start();
    CHECK(drive.since().empty());
    // It can be read again, and the newer ones still count.
    away.clear();
    drive.start();
    CHECK(drive.since() == "c" && parts() == all && drive.holds(game(2)) && drive.holds(game(1, 2)) && drive.holds(game(195, 1, 100)));
}

TEST(mending_through_failures_and_power_losses) {
    for (const bool power : {false, true}) {
        for (int at = 1; at < 40; ++at) {
            Lists drive;
            drive.save(games(1, 26), "a");
            drive.save({game(1, 2)}, "b");
            std::string& data = drive.files.files.at(drive.path(".games")).data;
            data[data.size() - 1024 + 10] ^= 1;  // the head of the newer one, before "b"
            drive.start();
            drive.read();
            (power ? drive.files.losePowerAt : drive.files.failAt) = drive.files.calls + at;
            drive.lists->mend(home, 10);
            if (power) drive.files.restart();
            drive.files.failAt = 0;
            drive.clock += 60;
            drive.start();
            CHECK(drive.since().empty());
            for (int id = 1; id < 26; ++id) CHECK(drive.holds(game(id)));
            CHECK(drive.lists->mend(home, 10) == Result::Ok && drive.save({game(1, 2)}, "c") == Result::Ok);
            drive.start();
            CHECK(drive.since() == "c" && drive.holds(game(1, 2)) && drive.lists->count(home, 10) == 25);
        }
    }
    // It never takes the room of games.
    Lists full;
    full.save(games(1, 6), "a");
    full.files.files.at(full.path(".games")).data[1024 + 10] ^= 1;
    full.start();
    full.files.space = rb::spareBytes;
    CHECK(full.since().empty() && full.lists->mend(home, 10) == Result::NoRoom && full.lists->count(home, 10) >= 4);
}

TEST(a_power_loss_at_each_call) {
    for (int at = 1; at < 12; ++at)
        for (const uint64_t kept : {0, 700, 1500, 100000}) {
            Lists drive;
            drive.lists->save_consoles(home, consoles);
            drive.save(games(1, 26), "a");
            drive.files.unflushedKept = kept;
            drive.files.losePowerAt = drive.files.calls + at;
            const Result games = drive.lists->save_games(home, 10, {game(3, 2), game(26)}, "b");
            drive.lists->save_consoles(home, {});
            const Result whole = drive.lists->save_order(home, 10, Sort::NameUp, order);
            drive.files.restart();
            drive.clock += 60;
            drive.start();
            std::vector<rb::Platform> found;
            RomOrder one;
            CHECK(drive.lists->consoles(home, found) && (found.empty() || same(found, consoles)));
            CHECK(drive.lists->order(home, 10, Sort::NameUp, one) == (whole == Result::Ok));
            for (int id = 1; id < 26; ++id) CHECK(id == 3 || drive.holds(game(id)));
            // Never the newer time without all of its games.
            const bool newer = drive.holds(game(3, 2)) && drive.holds(game(26));
            CHECK((newer || drive.since() == "a") && (games != Result::Ok || (newer && drive.since() == "b")));
            CHECK(drive.save({game(3, 2), game(26)}, "b") == Result::Ok && drive.holds(game(3, 2)) && drive.since() == "b");
        }
}

TEST(a_drive_that_is_away_or_full) {
    Lists drive;
    drive.files.space = rb::spareBytes + 100;
    CHECK(drive.lists->save_order(home, 10, Sort::NameUp, {std::vector<int>(100, 1)}) == Result::NoRoom && drive.save(games(1, 5)) == Result::NoRoom);
    CHECK(drive.lists->save_order(home, 10, Sort::NameUp, {{1}}) == Result::Ok);
    drive.files.space = 1ull << 40;
    drive.save(games(1, 5));
    int calls = 0;
    drive.files.before = [&](std::string_view, const std::string&) { ++calls, drive.files.failAt = drive.files.calls + 1; };
    RomOrder one;
    CHECK(!drive.lists->order(home, 10, Sort::NameUp, one) && !drive.lists->games(home, 10, {1})[0]);
    CHECK(drive.lists->save_order(home, 10, Sort::NameUp, order) == Result::Failed && drive.lists->save_games(home, 10, {game(9)}) == Result::Failed);
    // Then it isn't asked for a while.
    const int before = calls;
    drive.lists->games(home, 10, {2});
    CHECK(calls == before);
    drive.files.before = nullptr;
    drive.files.failAt = 0;
    drive.clock += 10;
    CHECK(drive.holds(game(1)) && drive.lists->order(home, 10, Sort::NameUp, one) && one.ids == std::vector{1});
}

TEST(short_of_memory) {
    int good = 0;
    for (bool done = false; !done; ++good) {
        CHECK(good < 2000);
        Lists drive;
        drive.save(games(1, 26), "a");
        drive.lists->save_order(home, 10, Sort::NameUp, order);
        const auto changed = games(20, 30, 2);
        {
            const ShortMemory memory(good);
            try {
                RomOrder one;
                std::vector<rb::Platform> found;
                drive.lists->order(home, 10, Sort::NameUp, one);
                drive.lists->games(home, 10, {1, 2, 3});
                drive.lists->save_games(home, 10, changed, "b");
                drive.lists->save_order(home, 10, Sort::NameUp, {{1, 2}});
                drive.lists->save_consoles(home, consoles);
                drive.lists->consoles(home, found);
            } catch (const std::bad_alloc&) {
            }
            done = !ShortMemory::failed();
        }
        // A part that was begun can be there without its file. Then it is read again.
        if (drive.save(changed, "b") != Result::Ok) CHECK(drive.save(changed, "b") == Result::Ok);
        for (int i = 0; i < 2; ++i, drive.start()) CHECK(drive.holds(game(1)) && drive.holds(game(19)) && drive.holds(game(20, 2)) && drive.holds(game(29, 2)) && drive.since() == "b");
        RomOrder one;
        CHECK(drive.lists->order(home, 10, Sort::NameUp, one) && (one == order || one.ids.size() == 2));
    }
    std::printf("  %d allocations\n", good);
}

// ---- The rest

TEST(games_that_are_gone) {
    Lists drive;
    drive.save(games(1, 26), "a");
    drive.lists->keep_only(home, 10, {3, 1});
    CHECK(drive.lists->count(home, 10) == 2 && drive.holds(game(1)) && !drive.holds(game(2)) && drive.since() == "a");
}

TEST(icons) {
    Lists drive;
    std::string png = "x";
    CHECK(!drive.lists->icon(home, "psp", png) && drive.lists->save_icon(home, "psp", "a picture") == Result::Ok);
    CHECK(drive.lists->save_icon(home, "large", std::string((64 << 10) + 1, 'a')) == Result::TooLong);
    drive.lists->save_icon(home, "none", "");
    drive.start();
    CHECK(drive.lists->icon(home, "psp", png) && png == "a picture" && drive.lists->icon(home, "none", png) && png.empty());
    CHECK(!drive.lists->icon(home, "large", png) && !drive.lists->icon(other, "psp", png));
}

TEST(two_threads) {
    Lists drive;
    // MemoryFiles is for one thread. The class's own lock has to be enough for it.
    drive.save(games(1, 26), "a");
    std::atomic<bool> stop = false;
    std::thread writer([&] {
        for (int version = 2; version < 9; ++version) {
            drive.lists->save_games(home, 10, games(1, 26, version), std::to_string(version));
            drive.lists->save_order(home, 10, Sort::NameUp, {{version}});
        }
        stop = true;
    });
    while (!stop) {
        const auto found = drive.lists->games(home, 10, {1, 25});
        CHECK(found[0] && found[1]);
        drive.lists->since(home, 10);
    }
    writer.join();
    CHECK(drive.holds(game(25, 8)) && drive.since() == "8");
}

TEST(how_much_they_take) {
    for (const int count : {1000, 29700}) {
        Lists drive;
        RomOrder names;
        for (int from = 1; from <= count; from += 25) {
            drive.save(games(from, std::min(from + 25, count + 1)), "2026-01-02T03:04:05+00:00");
            for (int i = from; i < std::min(from + 25, count + 1); ++i) names.ids.push_back(i);
        }
        drive.lists->save_order(home, 10, Sort::NameUp, names);
        const uint64_t bytes = drive.lists->used();
        drive.start();
        int calls = 0;
        uint64_t reads = 0;
        drive.files.before = [&](std::string_view, const std::string&) { ++calls; };
        const auto start = std::chrono::steady_clock::now();
        RomOrder one;
        drive.lists->order(home, 10, Sort::NameUp, one);
        drive.read();
        CHECK(drive.lists->games(home, 10, {1, 2, 3, 4, 5, 6, 7})[6].has_value());
        const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        reads += drive.lists->index_bytes();
        std::printf("  %d games: %llu bytes, %d calls to open, index %llu bytes, %lld ms here\n", count, static_cast<unsigned long long>(bytes), calls,
                    static_cast<unsigned long long>(reads), static_cast<long long>(took));
        CHECK(one == names && drive.lists->index_bytes() < static_cast<size_t>(count) * 16 && calls < count / 10 + 30);
    }
}

TEST_MAIN
