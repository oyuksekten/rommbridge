#include "../core/source/app_text.hpp"
#include "../core/source/job_time.hpp"
#include "check.hpp"

#include <string>
#include <vector>

using rb::Item;
using rb::JobSeconds;
using rb::Placement;
using rb::Speeds;
using rb::State;
using rb::WholeJob;

namespace {

constexpr uint64_t MB = 1 << 20, GB = 1 << 30;
constexpr uint64_t down = 79 * MB / 10;  // what a PS3 downloads in a second

rb::Placement files(const std::vector<std::pair<std::string, uint64_t>>& all) {
    Placement placed;
    for (const auto& [name, size] : all) {
        rb::RomFile file{};
        file.size = size;
        rb::Place place{"/dev_hdd0/ROMS/gb", name, rb::Check::RomHash};
        if (name.ends_with(".zip")) place.gameFolder = "/dev_hdd0/ROMS/gb";
        placed.files.push_back({file, place});
    }
    return placed;
}
Item item_of(const std::vector<std::pair<std::string, uint64_t>>& all) {
    Item item;
    item.id = "7";
    item.place = files(all);
    item.fileDone.assign(all.size(), 0);
    for (const auto& [name, size] : all) item.total += size;
    return item;
}
// As the queue shows them.
Item& set(Item& item, State state, int file, std::vector<uint64_t> have, uint64_t checked = 0, uint64_t work = 0) {
    item.state = state;
    item.file = file;
    item.fileDone = std::move(have);
    item.done = 0;
    for (const uint64_t bytes : item.fileDone) item.done += bytes;
    item.checked = checked;
    item.unpackWork = work;
    return item;
}

}  // namespace

TEST(expected_of_a_disc_image) {
    const auto time = rb::expected(files({{"Iron Tide.iso", 74 * GB / 10}}), {.download = down, .check = 60 * MB});
    CHECK(time && time->download / 60 == 15 && time->download % 60 >= 30 && time->check == 126 && time->unpack == 0);
    CHECK(time && time->all() == time->download + time->check);
    CHECK(time && rb::expected_text(*time) == "About 18 min: 16 to download, 2 to check");
}

TEST(nothing_without_speeds) {
    const Placement disc = files({{"a.iso", GB}}), zip = files({{"a.zip", GB}});
    CHECK(!rb::expected(disc, {}) && !rb::expected(disc, {.download = down}) && !rb::expected(disc, {.check = down}));
    CHECK(!rb::expected(zip, {.download = down, .check = down}));  // what a game doesn't need isn't missed
    CHECK(rb::expected(disc, {.download = down, .check = down}) && rb::expected(zip, {down, down, down}));
    CHECK(!rb::expected({}, {down, down, down}));
}

TEST(zip_counts_unpacking) {
    const auto time = rb::expected(files({{"a.zip", 600 * MB}, {"b.gb", 60 * MB}}), {.download = MB, .check = 10 * MB, .unpack = 5 * MB});
    CHECK(time && time->download == 660 && time->check == 66 && time->unpack == 120 && time->all() == 846);
    CHECK(time && rb::expected_text(*time) == "About 14 min: 11 to download, 1 to check, 2 to unpack");
}

TEST(texts_of_times) {
    CHECK(rb::expected_text({30, 29, 0}) == "Less than a minute");
    CHECK(rb::expected_text({50, 5, 5}) == "About 1 min");  // no part is as long as a minute
    CHECK(rb::expected_text({300, 10, 0}) == "About 5 min");
    // The parts always make the whole.
    CHECK(rb::expected_text({624, 144, 0}) == "About 13 min: 11 to download, 2 to check");
    CHECK(rb::expected_text({6600, 1080, 0}) == "About 2 h 8 min: 1 h 50 min to download, 18 min to check");
    CHECK(rb::expected_text({3600, 0, 0}) == "About 1 h");
    CHECK(rb::duration_text(59) == "less than a minute" && rb::duration_text(60) == "about 1 min" && rb::duration_text(840) == "about 14 min");
    CHECK(rb::duration_text(3570) == "about 1 h" && rb::duration_text(3900) == "about 1 h 5 min");
}

TEST(whole_never_goes_back) {
    const Speeds measured = {.download = 10 * MB, .check = 50 * MB, .unpack = 20 * MB};
    for (const Speeds& speeds : {Speeds{}, measured}) {
        Item item = item_of({{"a.zip", 600 * MB}, {"b.zip", 200 * MB}});
        const uint64_t a = 600 * MB, b = 200 * MB;
        WholeJob whole;
        int before = 0;
        const auto now = [&](State state, int file, std::vector<uint64_t> have, uint64_t checked = 0, uint64_t work = 0) {
            const int percent = whole.percent(set(item, state, file, std::move(have), checked, work), speeds);
            CHECK(percent >= before && percent < 100);
            return before = percent;
        };
        CHECK(now(State::Waiting, -1, {0, 0}) == 0);
        now(State::Downloading, -1, {0, 0});
        const int half = now(State::Downloading, 0, {a / 2, 0});
        CHECK(half > 10);
        now(State::Paused, -1, {a / 2 - 60 * MB, 0});  // what wasn't saved is lost
        now(State::Waiting, -1, {a / 2 - 60 * MB, 0});
        now(State::Downloading, 0, {a / 2 - 50 * MB, 0});
        const int loaded = now(State::Downloading, 0, {a, 0});
        now(State::Checking, 0, {a, 0}, a / 2);
        now(State::Paused, -1, {a, 0});
        now(State::Checking, 0, {a, 0}, 0);
        CHECK(now(State::Checking, 0, {a, 0}, a) > loaded);
        const int first = now(State::Downloading, -1, {a, 0});
        // The first file was damaged, so it starts again.
        CHECK(now(State::Downloading, 0, {0, 0}) == first && now(State::Downloading, 0, {a / 2, 0}) == first);
        now(State::Checking, 0, {a, 0}, a);
        CHECK(now(State::Downloading, 1, {a, b / 2}) > first);
        now(State::Checking, 1, {a, b}, b);
        const int all = now(State::Unpacking, -1, {a, b});
        CHECK(now(State::Unpacking, 0, {a, b}, GB, 4 * GB) > all);
        now(State::Unpacking, 0, {a, b}, 0, 4 * GB);  // from the start, after a pause
        now(State::Unpacking, 1, {a, b}, 4 * GB, 4 * GB);
        set(item, State::Ready, -1, {a, b});
        CHECK(whole.percent(item, speeds) == 100);
    }
    // The speeds are known from the middle on.
    Item item = item_of({{"a.iso", GB}});
    WholeJob whole;
    const int before = whole.percent(set(item, State::Checking, 0, {GB}, GB / 2), {});
    CHECK(before == 75 && whole.percent(item, {.download = 100 * MB, .check = MB}) == before);
    // Another item meanwhile doesn't change it.
    Item other = item_of({{"b.iso", GB}});
    other.id = "8";
    CHECK(whole.percent(set(other, State::Downloading, 0, {GB / 8}), {}) == 6);
    CHECK(whole.percent(set(item, State::Downloading, 0, {0}), {}) == before);
    // Once it was removed or finished, it begins again.
    whole.keep_only({other});
    CHECK(whole.percent(item, {}) == 0 && whole.percent(other, {}) == 6);
    whole.keep_only({set(other, State::Ready, -1, {GB})});
    CHECK(whole.percent(set(other, State::Downloading, 0, {0}), {}) == 0);
}

TEST(a_restart_in_the_middle_begins_there) {
    const Speeds speeds = {.download = 10 * MB, .check = 10 * MB};
    Item item = item_of({{"a.pkg", 100 * MB}, {"b.pkg", 100 * MB}});
    CHECK(WholeJob().percent(set(item, State::Downloading, 1, {100 * MB, 50 * MB}), speeds) == 62);
    // Before the queue has said which file it is at, the last whole one may not have been checked yet.
    CHECK(WholeJob().percent(set(item, State::Downloading, -1, {100 * MB, 100 * MB}), speeds) == 75);
}

TEST(ends_at_100_only_when_ready) {
    for (const Speeds& speeds : {Speeds{}, Speeds{down, down, down}}) {
        Item item = item_of({{"a.zip", GB}});
        WholeJob whole;
        CHECK(whole.percent(set(item, State::Unpacking, 0, {GB}, 2 * GB, 2 * GB), speeds) == 99);
        item = item_of({{"a.iso", GB}});
        CHECK(WholeJob().percent(set(item, State::Checking, 0, {GB}, GB), speeds) == 99);
        CHECK(WholeJob().percent(set(item, State::Ready, -1, {GB}), speeds) == 100);
    }
}

TEST(time_that_is_left) {
    const Speeds speeds = {.download = 10 * MB, .check = 50 * MB, .unpack = 20 * MB};
    const WholeJob whole;
    Item item = item_of({{"a.zip", 1000 * MB}, {"b.gb", 500 * MB}});
    CHECK(whole.left(item, speeds, 0) == 150 + 30 + 50);
    set(item, State::Downloading, 0, {500 * MB, 0});
    CHECK(whole.left(item, speeds, 0) == 100 + 30 + 50 && whole.left(item, speeds, 5 * MB) == 200 + 30 + 50);
    set(item, State::Checking, 0, {1000 * MB, 0}, 500 * MB);
    CHECK(whole.left(item, speeds, 0) == 50 + 20 + 50 && whole.left(item, speeds, 100 * MB) == 50 + 10 + 50);
    set(item, State::Downloading, 1, {1000 * MB, 500 * MB});
    CHECK(whole.left(item, speeds, 0) == 10 + 50);
    // Of the work, which is known only by then: its speed is that of the work too.
    set(item, State::Unpacking, 0, {1000 * MB, 500 * MB}, 1000 * MB, 4000 * MB);
    CHECK(whole.left(item, speeds, 0) == 37 && whole.left(item, speeds, 30 * MB) == 100);
    // A speed that isn't needed any more isn't missed.
    CHECK(whole.left(item, {}, 30 * MB) == 100 && !whole.left(item, {}, 0));
}

TEST(unknown_size) {
    const Speeds speeds = {down, down, down};
    CHECK(!rb::expected(files({{"a.iso", 0}}), speeds) && !rb::expected(files({{"a.iso", GB}, {"b.iso", 0}}), speeds));
    WholeJob whole;
    Item item = item_of({{"a.iso", 0}});
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Unpacking}) {
        set(item, state, 0, {0}, 5, 0);
        CHECK(!whole.left(item, speeds, down) && whole.percent(item, speeds) == 0);
    }
    item = {};  // its files couldn't be saved
    CHECK(!whole.left(item, speeds, down) && whole.percent(item, speeds) == 0);
}

TEST(speed_zero) {
    const Speeds speeds = {.download = 0, .check = 50 * MB, .unpack = 20 * MB};
    Item item = item_of({{"a.iso", GB}});
    set(item, State::Downloading, 0, {GB / 2});
    CHECK(!WholeJob().left(item, speeds, 0) && WholeJob().left(item, speeds, down) > 60);
    CHECK(WholeJob().percent(item, speeds) == 25);  // by bytes
    CHECK(!WholeJob().left(item, {down, down, down}, 1));  // 17 years would be no answer
}

TEST(a_time_that_is_too_long_is_none) {
    constexpr uint64_t most = 100 * 60 * 60;  // seconds
    CHECK(!rb::expected(files({{"Iron Tide.iso", 74 * GB / 10}}), {1, 1, 1}));
    CHECK(!rb::expected(files({{"a.iso", most / 2}}), {1, 1, 0}));
    const auto time = rb::expected(files({{"a.iso", most / 2 - 1}}), {1, 1, 0});
    CHECK(time && time->all() == most - 2);
}

TEST(speeds_as_text) {
    const Speeds speeds = {8283750, 62914560, 0};
    const std::string text = rb::speeds_text(speeds);
    CHECK(text == "download 8283750\ncheck 62914560\nunpack 0\n" && rb::read_speeds(text) == speeds);
    for (size_t size = 0; size < text.size(); ++size) CHECK(rb::read_speeds(text.substr(0, size)) == Speeds{});
    for (const std::string& bad : {text + "x", "x" + text, std::string("download -1\ncheck 1\nunpack 1\n"), std::string("download 1\ncheck 1\nunpack 99999999999999999999\n"),
                                  std::string("download 1\nunpack 1\ncheck 1\n"), std::string(400, '7')})
        CHECK(rb::read_speeds(bad) == Speeds{});
}

namespace {
struct Watched {
    rb::StepTimer timer;
    Speeds speeds = {};
    uint64_t second = 1000;
    int changes = 0;
    void look(const Item& item, uint64_t passed = 1) {
        second += passed;
        changes += timer.look({item}, second, speeds);
    }
};
}  // namespace

TEST(speeds_of_finished_steps) {
    Watched now;
    Item item = item_of({{"a.zip", 100 * MB}});
    for (uint64_t i = 0; i <= 10; ++i) now.look(set(item, State::Downloading, 0, {i * 10 * MB}));
    CHECK(now.changes == 0);
    for (uint64_t i = 0; i <= 12; ++i) now.look(set(item, State::Checking, 0, {100 * MB}, i * 8 * MB));
    CHECK(now.changes == 1 && now.speeds == (Speeds{.download = 10 * MB}));
    now.look(set(item, State::Unpacking, -1, {100 * MB}));
    CHECK(now.changes == 2 && now.speeds.check == 8 * MB);
    for (uint64_t i = 0; i <= 20; ++i) now.look(set(item, State::Unpacking, 0, {100 * MB}, i * 20 * MB, 400 * MB));
    CHECK(now.changes == 2);
    now.look(set(item, State::Ready, -1, {100 * MB}));
    CHECK(now.changes == 3 && now.speeds.unpack == 5 * MB);  // of the zip
    for (int i = 0; i < 100; ++i) now.look(item);
    CHECK(now.changes == 3);
}

TEST(steps_that_say_nothing_about_the_speed) {
    const Item paused = [] {
        Item item = item_of({{"a.iso", 100 * MB}});
        return set(item, State::Paused, -1, {90 * MB});
    }();
    const auto download = [&](uint64_t seconds, uint64_t each, const Item& after) {
        Watched now;
        Item item = item_of({{"a.iso", 100 * MB}});
        for (uint64_t i = 0; i <= seconds; ++i) now.look(set(item, State::Downloading, 0, {std::min(i * each, 100 * MB)}));
        now.look(after);
        return now.speeds.download;
    };
    Item checking = item_of({{"a.iso", 100 * MB}});
    set(checking, State::Checking, 0, {100 * MB});
    CHECK(download(10, 10 * MB, checking) == 10 * MB && download(9, 12 * MB, checking) == 0);
    CHECK(download(12, 5 * MB, paused) == 0);  // not finished
    Item failed = checking;
    failed.state = State::NeedsAttention;
    Watched now;
    for (uint64_t i = 0; i < 20; ++i) now.look(set(checking, State::Checking, 0, {100 * MB}, i * MB));
    now.look(failed);
    CHECK(now.changes == 0);

    // The seconds in which the server sends nothing don't count, and a clock that jumps starts it again.
    Item item = item_of({{"a.iso", 200 * MB}});
    const auto part = [&](uint64_t from, uint64_t to) {
        for (uint64_t i = from; i <= to; ++i) now.look(set(item, State::Downloading, 0, {i * 10 * MB}));
    };
    part(0, 10);
    for (item.silent = 1; item.silent < 40; ++item.silent) now.look(item);
    item.silent = 0;
    part(11, 20);
    now.look(set(item, State::Checking, 0, {200 * MB}));
    CHECK(now.speeds.download == 10 * MB);
    now.speeds = {};
    part(0, 9);
    now.second += 86400;
    part(10, 15);
    now.second -= 86400;
    part(16, 20);
    now.look(set(item, State::Checking, 0, {200 * MB}));
    CHECK(now.speeds == Speeds{});
}

TEST_MAIN
