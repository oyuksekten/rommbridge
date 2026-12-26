// Which game comes next on a PSP: small ones first, and those that the player moved to the top.
#include "../../core/source/queue_file.hpp"
#include "queue_tools.hpp"

#include <utility>

namespace {

using Strings = std::vector<std::string>;
constexpr uint64_t MB = 1 << 20;
const std::string folder = "ms0:/ROMs/snes/";

// Its id is its size in MB. Nothing is behind that size on the server, so it needs attention as soon as it is asked for.
Item sized(FakeHttp& http, int megabytes) {
    const std::string name = "game" + std::to_string(megabytes) + ".sfc";
    Item item = game(http, megabytes, {{name, "x"}}, folder);
    item.place.files[0].first.size = static_cast<uint64_t>(megabytes) * MB;
    return item;
}
std::vector<Item> several(FakeHttp& http, const std::vector<int>& sizes) {
    std::vector<Item> items;
    for (const int size : sizes) items.push_back(sized(http, size));
    return items;
}
Item real(FakeHttp& http, int id, size_t size) {
    return game(http, id, {{"game" + std::to_string(id) + ".sfc", bytes(size, id)}}, folder);
}
Strings order(World& world) {
    Strings ids;
    for (const Item& item : world->queue.items()) ids.push_back(item.id);
    return ids;
}
// The games in the order in which they were asked for.
Strings fetched(const World& world) {
    Strings ids;
    for (const rb::Fetch& fetch : world.http.fetches) {
        const size_t at = fetch.url.find("/api/roms/") + 10;
        ids.push_back(fetch.url.substr(at, fetch.url.find('/', at) - at));
    }
    return ids;
}
// Saves the changes and downloads nothing.
void save(World& world) {
    const rb::Account account = std::exchange(world->account, {});
    world->run();
    world->account = account;
}

}  // namespace

TEST(small_games_go_first) {
    for (const bool together : {true, false}) {
        World world;
        const std::vector<Item> games = several(world.http, {700, 1, 900, 2});
        if (together) world->queue.add(games);
        else
            for (const Item& one : games) world->queue.add({one});
        const Strings wanted = {"1", "2", "700", "900"};
        CHECK(order(world) == wanted);
        save(world);
        world.start();
        CHECK(order(world) == wanted);
        world->run();
        CHECK(fetched(world) == wanted);
    }
}

TEST(small_is_the_whole_download_below_32_mb) {
    World world;
    Item two = game(world.http, 2, {{"a.sfc", "x"}, {"b.sfc", "x"}}, folder);
    for (auto& [file, place] : two.place.files) file.size = 16 * MB;
    Item below = sized(world.http, 32);
    below.id = "below";
    below.place.files[0].first.size -= 1;
    below.place.files[0].second.name = "below.sfc";
    world->queue.add({sized(world.http, 32), two, below});
    CHECK(order(world) == (Strings{"below", "32", "2"}));
}

TEST(small_games_come_right_after_a_running_large_one) {
    World world;
    world->queue.add(several(world.http, {700, 800}));
    world.http.onFetch = [&] {
        if (world.http.fetches.size() > 1) return;
        world->queue.add(several(world.http, {1, 900, 2}));
        CHECK(order(world) == (Strings{"700", "1", "2", "800", "900"}));
    };
    world->run();
    CHECK(fetched(world) == (Strings{"700", "1", "2", "800", "900"}));
}

TEST(small_games_come_after_a_large_one_that_has_begun) {
    World world(4 * MB);
    world.http.chunk = MB;
    const Item large = real(world.http, 50, 33 * MB);
    world->queue.add({large, sized(world.http, 700)});
    world.http.onChunk = [&](size_t sent) {
        if (sent == 9 * MB) world->stop = true;
    };
    world->run();
    world.http.onChunk = {};
    world.start(4 * MB);
    CHECK(world->item("50").done > 0);
    world->queue.add({sized(world.http, 1)});
    CHECK(order(world) == (Strings{"50", "1", "700"}));
    // Those that are finished stand where they finished, and hold no place.
    world->run();
    CHECK(world.complete(large));
    world->queue.add(several(world.http, {800, 2}));
    const Strings now = order(world);
    CHECK(std::ranges::find(now, "2") < std::ranges::find(now, "800"));
}

TEST(to_the_top) {
    World world;
    world->queue.add(several(world.http, {700, 1, 900, 2}));
    world->queue.to_top("900");
    CHECK(order(world) == (Strings{"900", "1", "2", "700"}));
    world->queue.add({sized(world.http, 3)});
    CHECK(order(world) == (Strings{"900", "1", "2", "3", "700"}));
    for (int restarts = 0; restarts < 2; ++restarts) {
        save(world);
        world.start();
    }
    world->queue.add({sized(world.http, 4)});
    CHECK(order(world) == (Strings{"900", "1", "2", "3", "4", "700"}));
    world->queue.to_top("700");
    CHECK(order(world) == (Strings{"700", "900", "1", "2", "3", "4"}));
    world->queue.add({sized(world.http, 5)});
    CHECK(order(world) == (Strings{"700", "900", "1", "2", "3", "4", "5"}));
    world->run();
    CHECK(fetched(world) == (Strings{"700", "900", "1", "2", "3", "4", "5"}));
}

TEST(to_the_top_behind_the_running_one) {
    World world;
    world->queue.add(several(world.http, {700, 800, 900}));
    world.http.onFetch = [&] {
        if (world.http.fetches.size() > 1) return;
        world->queue.to_top("900");
        CHECK(order(world) == (Strings{"700", "900", "800"}));
        world->queue.to_top("700");
        CHECK(order(world) == (Strings{"700", "900", "800"}));
        world->stop = true;
    };
    world->run();
    // The one that was running had no byte yet. A small game still doesn't pass the one at the top.
    world.start();
    world->queue.add({sized(world.http, 1)});
    CHECK(order(world) == (Strings{"700", "900", "1", "800"}));
}

TEST(to_the_top_does_nothing_for_finished_and_unknown_ones) {
    World world;
    const Item done = real(world.http, 7, 1000);
    world->queue.add({done});
    world->run();
    world->queue.add(several(world.http, {700, 1}));
    const Strings before = order(world);
    world->queue.to_top("7");
    world->queue.to_top("12345");
    world->queue.to_top("");
    CHECK(order(world) == before && world->state("7") == State::Ready);
    world->queue.remove("1");
    world->queue.to_top("1");
    CHECK(order(world).size() == 2);
}

TEST(to_the_top_does_nothing_for_the_one_that_is_just_finishing) {
    World world;
    const Item first = real(world.http, 1, 300), second = real(world.http, 2, 300);
    world->queue.add({first, second});
    int asked = 0;
    // The record that says that it is finished is being written, and the player doesn't see it as finished yet.
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "write_atomic" || path != queueFile || !world.complete(first) || world->state("1") == State::Ready) return;
        ++asked;
        const Strings before = order(world);
        world->queue.to_top("1");
        CHECK(order(world) == before);
    };
    world->run();
    CHECK(asked > 0 && order(world) == (Strings{"1", "2"}) && world->all_ready());
}

TEST(the_top_is_saved_also_with_a_zip) {
    for (const bool zip : {false, true})
        for (const bool top : {false, true}) {
            World world;
            rb::Entries entries, read;
            entries.push_back(std::make_unique<rb::Entry>());
            rb::Entry& entry = *entries.back();
            entry.item = sized(world.http, 700);
            if (zip) {
                entry.item.place.files[0].second.check = rb::Check::SizeOnly;
                entry.item.place.files[0].second.gameFolder = "ms0:/ROMs/snes";
            }
            entry.parts.resize(1);
            entry.top = top;
            const std::string text = rb::to_text(entries, false);
            bool paused = true;
            CHECK(rb::from_text(text, read, paused) == rb::Loaded::All && read.size() == 1 && !paused);
            CHECK(read.size() == 1 && read[0]->top == top && rb::has_zip(read[0]->item) == zip && rb::to_text(read, false) == text);
        }
}

TEST(a_power_loss_while_the_one_at_the_top_gets_its_name) {
    int calls = 0;
    const auto run = [&](int losePowerAt) {
        World world;
        const Item one = real(world.http, 1, 300), two = real(world.http, 2, 300);
        world->queue.add({two, one});
        world->queue.to_top("1");
        world.files.losePowerAt = losePowerAt;
        world.files.lastCallDone = true;
        world->run();
        if (losePowerAt == 0) calls = world.files.calls;
        world.files.restart();
        world.start();
        if (world->queue.items().empty()) world->queue.add({two, one});
        for (int i = 0; i < 20; ++i) {
            ++world.clock;
            world->run();
        }
        for (const auto& [path, file] : world.files.files) CHECK(!path.starts_with(data + "/queue.bad"));
        CHECK(world.complete(one) && world.complete(two) && world->all_ready() && world->queue.items().size() == 2);
    };
    run(0);
    CHECK(calls > 40);
    for (int at = 1; at <= calls && !check::failed; ++at) run(at);
}

namespace {

std::vector<std::string> records(const std::string& text) {
    std::vector<std::string> found;
    for (size_t at = text.find("\n\n"); at != text.npos;) {
        const size_t next = text.find("\n\n", at + 2);
        found.push_back(text.substr(at + 2, next == text.npos ? next : next - at - 1));
        at = next;
    }
    return found;
}
// The number at the end of a record's first line, over the rest of it.
std::string check_number(const std::string& record) {
    uint64_t value = 14695981039346656037ull;
    for (const char c : record) value = (value ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    return std::to_string(value);
}

}  // namespace

// An app from before knows only records that begin with "item", and each has the number of fields that it had then. It leaves out
// every other record, and keeps the items around it.
TEST(an_older_app_can_read_an_item_at_the_top) {
    for (const bool zip : {false, true}) {
        World world;
        rb::Entries entries;
        for (const int size : {700, 800}) {
            rb::Entry& entry = *entries.emplace_back(std::make_unique<rb::Entry>());
            entry.item = sized(world.http, size);
            if (zip) {
                entry.item.place.files[0].second.check = rb::Check::SizeOnly;
                entry.item.place.files[0].second.gameFolder = "ms0:/ROMs/snes";
            }
            entry.parts.resize(1);
        }
        const std::string before = rb::to_text(entries, false);
        entries[0]->top = true;
        const std::string text = rb::to_text(entries, false);
        std::vector<std::string> items = records(text), others = items;
        std::erase_if(items, [](const std::string& record) { return !record.starts_with("item\t"); });
        std::erase_if(others, [](const std::string& record) { return record.starts_with("item\t"); });
        CHECK(others.size() == 1 && text != before);
        std::vector<std::string> old = records(before);
        old.back().erase(old.back().find("end\n"));
        items.back().erase(std::min(items.back().find("end\n"), items.back().size()));
        for (std::string* one : {&old[0], &old[1], &items[0], &items[1]}) one->erase(one->find_last_not_of('\n') + 1);
        CHECK(items == old);
    }
}

// The first files that knew the top had it in the item, after the number of games from its zips.
TEST(the_top_in_the_item_is_still_read) {
    World world;
    rb::Entries entries, read;
    rb::Entry& entry = *entries.emplace_back(std::make_unique<rb::Entry>());
    entry.item = sized(world.http, 700);
    entry.parts.resize(1);
    const std::string text = rb::to_text(entries, false);
    const size_t begin = text.find("item\t"), line = text.find('\n', begin), end = text.find("end\n", line);
    const std::string item = text.substr(begin, text.rfind('\t', line) - begin) + "\t0\t1", files = text.substr(line + 1, end - line - 1);
    const std::string old = text.substr(0, begin) + item + '\t' + check_number(item + files) + '\n' + files + "end\n";
    bool paused = false;
    CHECK(rb::from_text(old, read, paused) == rb::Loaded::All && read.size() == 1 && read[0]->top && !paused);
    entry.top = true;
    CHECK(rb::to_text(read, false) == rb::to_text(entries, false) && rb::to_text(read, false) != old);
}

// Only the place at the top is lost then, and not by what the app knows the game.
TEST(a_damaged_top_costs_nothing_else) {
    World world;
    rb::Entries entries, read;
    for (const int id : {1, 2}) {
        rb::Entry& entry = *entries.emplace_back(std::make_unique<rb::Entry>());
        entry.item = real(world.http, id, 300);
        entry.item.rom.platformSlug = "psp";
        entry.item.rom.fsName = "Name " + entry.item.id;
        entry.item.place.files[0].first.discId = "ABCD1234" + entry.item.id;
        entry.parts.resize(entry.item.place.files.size());
        entry.top = true;
    }
    const std::string text = rb::to_text(entries, false);
    const auto knows = [&](size_t at) {
        return read.at(at)->item.rom.fsName == entries[at]->item.rom.fsName &&
               read[at]->item.place.files.at(0).first.discId == entries[at]->item.place.files[0].first.discId;
    };
    bool paused = true;
    CHECK(rb::from_text(text, read, paused) == rb::Loaded::All && read.size() == 2 && knows(0) && knows(1) && read[0]->top);
    const size_t top = text.find("top\t"), end = text.find('\n', top);
    int wrong = 0;
    for (size_t at = top; at <= end; ++at) {
        std::string damaged = text;
        damaged[at] ^= 1;
        const bool fine = rb::from_text(damaged, read, paused) == rb::Loaded::SomeLost && read.size() == 2 && !read[0]->top && read[1]->top && knows(1);
        // The line's end belongs to the next record too.
        wrong += !fine || (at < end && !knows(0));
    }
    // Of a damaged item nothing goes to the one before it.
    std::string damaged = text;
    damaged[text.find("item\t2")] ^= 1;
    CHECK(rb::from_text(damaged, read, paused) == rb::Loaded::SomeLost && read.size() == 1 && knows(0));
    CHECK(wrong == 0);
}

TEST_MAIN
