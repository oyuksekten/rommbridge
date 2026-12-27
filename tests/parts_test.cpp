// What small records add to Parts. Its format, power losses, damage and other programs are in psp/saved_covers_test.cpp.
#include "../core/source/parts.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/console.hpp"
#include "short_memory.hpp"

using rb::Parts;
using Saved = Parts::Saved;

namespace {

const std::string server = "https://romm.example.com:443", folder = "/drive/lists";

std::string text(uint32_t name, uint32_t version, size_t size) {
    std::string result = "record " + std::to_string(name) + " version " + std::to_string(version) + " ";
    while (result.size() < size) result += static_cast<char>('a' + result.size() % 23);
    return result;
}

struct Small {
    MemoryFiles files;
    uint64_t clock = 1000;
    std::unique_ptr<Parts> parts;
    int reads = 0, writes = 0;

    Small() {
        files.before = [this](std::string_view name, const std::string&) {
            reads += name == "read";
            writes += name == "append";
        };
        start();
    }
    void start() {
        // Parts of 64 KB, so that a few hundred records fill some.
        parts = std::make_unique<Parts>(files, folder, [this] { return clock; },
                                        Parts::Format{.magic = "RBTS", .ending = ".test", .version = 1, .partBytes = 64 << 10, .mostRecords = 100,
                                                      .longest = 20 << 10, .readBytes = 16 << 10, .movesLast = true,
                                                      .others = [](std::string_view name) { return name.ends_with(".order"); }});
        while (parts->read_on(server, "7")) {}
    }
    static std::vector<Parts::Record> records(uint32_t from, uint32_t to, uint32_t version = 1, size_t size = 300) {
        std::vector<Parts::Record> all;
        for (uint32_t i = from; i < to; ++i) all.push_back({{i, version}, text(i, version, size)});
        return all;
    }
    Saved save(uint32_t from, uint32_t to, uint32_t version = 1, size_t size = 300) {
        return parts->save_all(server, "7", records(from, to, version, size), 0);
    }
    bool holds(uint32_t from, uint32_t to, uint32_t version = 1, size_t size = 300) {
        std::vector<uint32_t> names;
        for (uint32_t i = to; i-- > from;) names.push_back(i);
        const auto all = parts->read_all(server, "7", names);
        for (size_t i = 0; i < names.size(); ++i)
            if (all[i] != text(names[i], version, size) || parts->version_of(server, "7", names[i]) != version) return false;
        return true;
    }
    std::string path(int number) const { return parts->server_folder(server) + "/7-" + std::to_string(number) + ".test"; }
    size_t count() const { return files.files.size(); }
};

}  // namespace

TEST(many_records_take_few_calls) {
    Small drive;
    CHECK(drive.save(1, 26) == Saved::Ok && drive.writes == 1 && drive.holds(1, 26));
    drive.reads = 0;
    CHECK(drive.holds(1, 26) && drive.reads == 1);
    CHECK(drive.save(26, 500) == Saved::Ok && drive.holds(1, 500) && drive.count() == 5);
    drive.start();
    CHECK(drive.holds(1, 500) && !drive.parts->has_gaps(server, "7"));
    // What isn't there, and a long one between the others.
    CHECK(drive.save(500, 501, 1, 20 << 10) == Saved::Ok && drive.save(501, 503) == Saved::Ok);
    const auto some = drive.parts->read_all(server, "7", {502, 900, 500, 3});
    CHECK(some[0] == text(502, 1, 300) && !some[1] && some[2] == text(500, 1, 20 << 10) && some[3] == text(3, 1, 300));
    CHECK(drive.parts->version_of(server, "7", 900) == Parts::damaged);
}

TEST(the_same_records_write_nothing) {
    Small drive;
    drive.save(1, 100);
    const auto before = drive.files.calls;
    CHECK(drive.save(1, 100) == Saved::Ok && drive.files.calls == before);
    // Only the new ones among them.
    const uint64_t used = drive.parts->used();
    CHECK(drive.save(1, 101) == Saved::Ok && drive.parts->used() == used + 512);
}

TEST(a_long_one_is_not_saved) {
    Small drive;
    auto records = Small::records(1, 3);
    records.push_back({{3, 1}, std::string((20 << 10) + 1, 'a')});
    CHECK(drive.parts->save_all(server, "7", records, 0) == Saved::TooLong && drive.count() == 0);
}

TEST(what_is_left_in_an_old_part_moves) {
    Small drive;
    drive.save(1, 250);  // 100 and 100 of them fill two parts
    CHECK(drive.count() == 3);
    const std::string first = drive.files.files.at(drive.path(1)).data;
    drive.save(1, 60, 2);
    CHECK(drive.files.files.at(drive.path(1)).data == first);
    CHECK(drive.save(60, 85, 2) == Saved::Ok && !drive.files.files.contains(drive.path(1)));
    for (int i = 0; i < 2; ++i, drive.start()) CHECK(drive.holds(1, 85, 2) && drive.holds(85, 250));
    // It never takes the room of games.
    Small full;
    full.save(1, 250);
    full.save(1, 60, 2);
    full.files.space = rb::spareBytes + (64 << 10) - 1;
    CHECK(full.save(60, 85, 2) == Saved::Ok && full.files.files.contains(full.path(1)) && full.holds(1, 85, 2) && full.holds(85, 250));
    full.files.space = rb::spareBytes;
    CHECK(full.save(85, 86, 2) == Saved::NoRoom && full.holds(85, 250));
}

// At each call: whatever is known afterwards is right, and the old part only goes once all of it is in another one.
TEST(moving_through_failures_and_power_losses) {
    for (const bool power : {false, true}) {
        int calls = 1000;
        for (int at = 1; at <= calls; ++at) {
            Small drive;
            drive.save(1, 250);
            drive.save(1, 60, 2);
            const int before = drive.files.calls;
            (power ? drive.files.losePowerAt : drive.files.failAt) = at == calls ? 0 : before + at;
            const Saved result = drive.save(60, 85, 2);
            if (at == 1) {
                Small whole;
                whole.save(1, 250);
                whole.save(1, 60, 2);
                const int start = whole.files.calls;
                whole.save(60, 85, 2);
                calls = whole.files.calls - start + 1;
            }
            if (power) drive.files.restart();
            drive.files.failAt = 0;
            drive.clock += 60;
            drive.start();
            CHECK(drive.holds(1, 60, 2) && drive.holds(85, 250));
            for (uint32_t i = 60; i < 85; ++i) CHECK(drive.holds(i, i + 1, 2) || (result != Saved::Ok && drive.holds(i, i + 1)));
        }
        CHECK(calls > 8 && calls < 40);
    }
}

TEST(the_unwanted_ones_go_with_their_part) {
    Small drive;
    drive.save(1, 250);
    drive.parts->keep_only(server, "7", [](uint32_t record) { return record > 80; });
    CHECK(!drive.holds(1, 2) && drive.holds(81, 250) && drive.count() == 3);
    CHECK(drive.save(90, 91, 2) == Saved::Ok && drive.count() == 2);
    drive.start();
    CHECK(!drive.holds(1, 2) && drive.holds(81, 90) && drive.holds(90, 91, 2) && drive.holds(91, 250));
}

TEST(a_gap_is_known) {
    const auto gaps = [](const std::function<void(Small&)>& damage) {
        Small drive;
        drive.save(1, 250);
        damage(drive);
        drive.start();
        return drive.parts->has_gaps(server, "7");
    };
    CHECK(!gaps([](Small&) {}));
    // The end is cut: nothing came later.
    CHECK(!gaps([](Small& drive) { drive.files.files.at(drive.path(3)).data.resize(700); }));
    CHECK(!gaps([](Small& drive) { drive.files.files.erase(drive.path(3)); }));
    // A head in the middle of a part without a list, and the start of an earlier part.
    CHECK(gaps([](Small& drive) { drive.files.files.at(drive.path(3)).data[1030] ^= 1; }));
    CHECK(gaps([](Small& drive) { drive.files.files.at(drive.path(1)).data[3] ^= 1; }));
    // A damaged record is noticed when it is read.
    Small drive;
    drive.save(1, 5);
    drive.files.files.at(drive.path(1)).data[1024 + 40] ^= 1;
    drive.start();
    CHECK(drive.holds(1, 2) && !drive.holds(2, 3) && drive.holds(3, 5) && drive.parts->version_of(server, "7", 2) == Parts::damaged);
    CHECK(drive.save(2, 3) == Saved::Ok && drive.holds(1, 5));
}

// A record that is damaged in a part whose others move leaves an empty one, and no older one comes back.
TEST(an_older_record_never_comes_back) {
    Small drive;
    drive.save(300, 301);     // in the first part
    drive.save(1, 100);       // and this fills it
    drive.save(300, 301, 2);  // in the second one, with 99 more
    drive.save(101, 200);
    drive.save(200, 210);
    std::string& data = drive.files.files.at(drive.path(2)).data;
    const size_t at = data.find("record 300 version 2");
    CHECK(at != data.npos);
    data[at] ^= 1;
    drive.start();
    drive.save(101, 180, 2);
    CHECK(!drive.files.files.contains(drive.path(2)));
    for (int i = 0; i < 2; ++i, drive.start()) CHECK(!drive.holds(300, 301) && !drive.holds(300, 301, 2) && drive.holds(180, 210) && drive.holds(1, 100));
}

TEST(other_files_are_counted_and_deleted_too) {
    Small drive;
    drive.save(1, 5);
    const std::string place = drive.parts->server_folder(server);
    drive.files.write_atomic(place + "/7-name.order", std::string(1000, 'a'));
    drive.files.write_atomic(place + "/mine.txt", "mine");
    CHECK(drive.parts->count() && drive.parts->used() == 5 * 512 + 1000);
    drive.parts->other_changed(1000, 3000);
    CHECK(drive.parts->used() == 5 * 512 + 3000);
    while (drive.parts->remove_old()) {}  // only looks at parts
    CHECK(drive.count() == 3 && drive.parts->remove_server(server, [] { return true; }) && drive.count() == 1);
}

TEST(short_of_memory) {
    for (int good = 0; good < 400; ++good) {
        Small drive;
        drive.save(1, 90);
        const auto records = Small::records(80, 120, 2);
        {
            const ShortMemory memory(good);
            try {
                drive.parts->save_all(server, "7", records, 0);
                drive.parts->read_all(server, "7", {1, 2, 3});
            } catch (const std::bad_alloc&) {
            }
            if (!ShortMemory::failed()) good = 400;
        }
        // A part that was begun can be there without its file. Then the shelf is read again.
        while (drive.parts->read_on(server, "7")) {}
        if (drive.save(80, 120, 2) != Saved::Ok) {
            drive.clock += 60;
            while (drive.parts->read_on(server, "7")) {}
            CHECK(drive.save(80, 120, 2) == Saved::Ok);
        }
        for (int i = 0; i < 2; ++i, drive.start()) CHECK(drive.holds(1, 80) && drive.holds(80, 120, 2));
    }
}

TEST_MAIN
