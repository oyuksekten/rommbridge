// The covers on the memory stick: they come back whole or not at all, whatever happens to the files.
#include "check.hpp"
#include "memory_files.hpp"
#include "stick_files.hpp"
#include "../../core/source/saved_covers.hpp"

#include <chrono>
#include <cstdio>
#include <optional>

using rb::CoverName;
using rb::SavedCovers;
using From = SavedCovers::From;
using Known = SavedCovers::Known;
using Read = SavedCovers::Read;
using Saved = SavedCovers::Saved;

namespace {

const std::string home = "https://romm.example.com:443", other = "http://other.example.com:80";
const std::string folder = "ms0:/PSP/GAME/ROMMBRIDGE/data/covers";
constexpr size_t usual = 46'136;  // what a PSP's cover takes

std::string picture(int number, size_t size = usual) {
    std::string made(size, '\0');
    uint32_t state = static_cast<uint32_t>(number) * 2654435761u + 1;
    for (char& byte : made) byte = static_cast<char>((state = state * 1103515245u + 12345u) >> 16);
    return made;
}
CoverName cover(int number, const std::string& version = "1", const std::string& console = "snes") {
    return {console, "/assets/romm/resources/roms/4/" + std::to_string(number) + "/cover/small.png?ts=" + version};
}

struct Covers {
    MemoryFiles files;
    uint64_t now = 100;
    std::optional<SavedCovers> saved;

    Covers() { start(); }
    // As after a restart of the app.
    Covers& start() {
        files.restart();
        saved.emplace(files, folder, [this] { return now; });
        return *this;
    }
    void read_all(const std::string& origin = home, const std::string& console = "snes") {
        while (saved->read_on(origin, console)) {}
    }
    Saved save(int number, const std::string& version = "1", From from = From::Browsing) {
        return saved->save(home, cover(number, version), picture(number), from);
    }
    // What the player would see: the picture, or nothing.
    std::string shown(const CoverName& name, const std::string& origin = home) {
        read_all(origin, name.console);
        std::string found;
        if (saved->look(origin, name) != Known::Here || saved->read(origin, name, found) != Read::Ok) found.clear();
        return found;
    }
    bool here(int number, const std::string& version = "1") { return shown(cover(number, version)) == picture(number); }
    bool gone(int number, const std::string& version = "1") { return shown(cover(number, version)).empty(); }
    std::vector<std::string> paths() const {
        std::vector<std::string> all;
        for (const auto& [path, file] : files.files) all.push_back(path);
        return all;
    }
    std::string& part(size_t which) { return files.files.at(paths().at(which)).data; }
};

}  // namespace

TEST(a_saved_cover_comes_back) {
    Covers covers;
    CHECK(covers.saved->ready());
    CHECK(covers.saved->look(home, cover(1)) == Known::Unread);
    covers.read_all();
    CHECK(covers.saved->look(home, cover(1)) == Known::Missing);
    CHECK(covers.save(1) == Saved::Ok && covers.save(2) == Saved::Ok);
    CHECK(covers.here(1) && covers.here(2) && covers.gone(3));
    covers.start();
    CHECK(covers.here(1) && covers.here(2) && covers.gone(3));
    // Saved again it takes no room.
    const size_t size = covers.part(0).size();
    CHECK(covers.save(1) == Saved::Ok && covers.part(0).size() == size);
    // It goes on in the same file.
    CHECK(covers.save(3) == Saved::Ok && covers.paths().size() == 1);
    CHECK(covers.start().here(3));
}

TEST(a_game_without_a_picture_is_known) {
    Covers covers;
    CHECK(covers.saved->save(home, cover(1), "", From::Browsing) == Saved::Ok);
    for (int i = 0; i < 2; ++i, covers.start()) {
        covers.read_all();
        std::string found = "x";
        CHECK(covers.saved->look(home, cover(1)) == Known::Here);
        CHECK(covers.saved->read(home, cover(1), found) == Read::None && found.empty());
    }
}

// The bytes themselves, so that no console writes them the other way round.
TEST(the_files_have_one_byte_order) {
    Covers covers;
    CHECK(covers.saved->save(home, cover(1), "abc", From::All) == Saved::Ok);
    const std::string& data = covers.part(0);
    CHECK(data.size() == 1024);
    CHECK(data.substr(0, 8) == std::string("RBCV\1\0\0\0", 8));
    CHECK(data.substr(8, 16) == std::string("\1\0\0\0\0\0\0\0\1\0\0\0\0\0\0\0", 16));  // from "all", version 1
    CHECK(data.substr(512, 8) == std::string("RBCV\2\0\0\0", 8));
    CHECK(data.substr(512 + 20, 4) == std::string("\3\0\0\0", 4));
    CHECK(data.substr(512 + 24, 4) == std::string("\xc2\x41\x24\x35", 4));  // the crc32 of "abc", 0x352441c2
    CHECK(data.substr(512 + 32, 4) == std::string("abc\0", 4));
}

TEST(no_file_tells_whose_it_is) {
    Covers covers;
    covers.save(1);
    CHECK(covers.paths().size() == 1);
    for (const char* secret : {"example", "romm", "443", "assets"}) {
        CHECK(!covers.paths()[0].substr(folder.size()).contains(secret));
        CHECK(!covers.part(0).contains(secret));
    }
}

TEST(names_that_windows_and_fat_take) {
    Covers covers;
    int number = 0;
    for (const std::string& console : std::vector<std::string>{"Game Boy", "a/b\\c:d*e?f\"g<h>i|j", "con", "..", "", "ps.", std::string(300, 'x')}) {
        ++number;
        CHECK(covers.saved->save(home, cover(number, "1", console), picture(number), From::Browsing) == Saved::Ok);
        CHECK(covers.shown(cover(number, "1", console)) == picture(number));
    }
    for (const std::string& path : covers.paths()) {
        const std::string name = path.substr(path.rfind('/') + 1);
        CHECK(path.substr(0, path.rfind('/')).size() == folder.size() + 17);
        CHECK(name.size() < 80 && name.find_first_of("\\:*?\"<>|") == name.npos && name.ends_with(".covers"));
    }
}

TEST(a_changed_cover_replaces_the_old_one) {
    Covers covers;
    covers.save(1);
    CHECK(covers.gone(1, "2"));
    CHECK(covers.save(1, "2") == Saved::Ok);
    for (int i = 0; i < 2; ++i, covers.start()) CHECK(covers.here(1, "2") && covers.gone(1, "1"));
    // Also when the old one is in a later part than the open one.
    CHECK(covers.save(1, "3", From::All) == Saved::Ok && covers.save(1, "4", From::Browsing) == Saved::Ok);
    for (int i = 0; i < 2; ++i, covers.start()) CHECK(covers.here(1, "4") && covers.gone(1, "3"));
}

TEST(the_console_is_in_the_path) {
    CHECK(rb::cover_name("/assets/romm/resources/roms/4/17/cover/small.png?ts=2026-01-01 10:00:00").console == "4");
    CHECK(rb::cover_name("/assets/romm/resources/roms/4/17/cover/small.png?ts=1").path == "/assets/romm/resources/roms/4/17/cover/small.png?ts=1");
    for (const char* path : {"", "/covers/1.png", "/roms/", "/roms//1.png", "/x/roms/4", "/x.png?a=/roms/4/1"})
        CHECK(rb::cover_name(path).console == "other");
}

TEST(a_console_has_parts_of_four_megabytes) {
    Covers covers;
    for (int i = 1; i <= 200; ++i) CHECK(covers.save(i) == Saved::Ok);
    CHECK(covers.paths().size() == 3);
    for (const std::string& path : covers.paths()) CHECK(covers.files.files.at(path).data.size() <= SavedCovers::partBytes);
    CHECK(covers.part(0).size() > SavedCovers::partBytes - 60'000);
    covers.start();
    // A full part is known by its list alone: size, start, list.
    covers.files.calls = 0;
    covers.saved->read_on(home, "snes");
    covers.saved->read_on(home, "snes");
    CHECK(covers.files.calls == 4);
    for (int i = 1; i <= 200; ++i) CHECK(covers.here(i));
    // Covers from "all" are in parts of their own, and both go on after a restart.
    CHECK(covers.save(201, "1", From::All) == Saved::Ok && covers.paths().size() == 4);
    covers.start().save(202);
    covers.save(203, "1", From::All);
    CHECK(covers.paths().size() == 4 && covers.start().here(202) && covers.here(203));
}

TEST(a_part_that_was_replaced_goes) {
    Covers covers;
    for (int i = 1; i <= 95; ++i) covers.save(i);
    CHECK(covers.paths().size() == 2);
    for (int i = 1; i <= 80; ++i) CHECK(covers.save(i, "2") == Saved::Ok);
    CHECK(!covers.paths()[0].ends_with("-1.covers"));
    for (int i = 0; i < 2; ++i, covers.start()) {
        for (int one = 1; one <= 80; ++one) CHECK(covers.here(one, "2"));
        CHECK(covers.here(95));
    }
}

// The power goes at each call while three covers are saved, with every kind of rest.
TEST(a_power_loss_at_each_write) {
    for (const bool vanish : {false, true})
        for (const uint64_t kept : {uint64_t{0}, uint64_t{10}, uint64_t{512}, uint64_t{20'000}, uint64_t{1} << 30})
            for (int at = 1; at < 60; ++at) {
                Covers covers;
                covers.save(1);
                covers.files.calls = 0;
                covers.files.losePowerAt = at;
                covers.files.unflushedKept = kept;
                covers.files.newFilesVanish = vanish;
                bool saved[5] = {};
                for (int i = 2; i < 5; ++i) saved[i] = covers.save(i, "1", i == 3 ? From::All : From::Browsing) == Saved::Ok;
                covers.now += 100;
                covers.start();
                CHECK(covers.here(1));
                for (int i = 2; i < 5; ++i) CHECK(covers.here(i) || (!saved[i] && covers.gone(i)));
                // And it goes on.
                for (int i = 2; i < 7; ++i) CHECK(covers.save(i) == Saved::Ok);
                covers.start();
                for (int i = 1; i < 7; ++i) CHECK(covers.here(i));
            }
}

TEST(a_call_that_fails) {
    for (int at = 1; at < 40; ++at) {
        Covers covers;
        covers.save(1);
        covers.start();
        covers.files.calls = 0;
        covers.files.failAt = at;
        bool saved[6] = {};
        for (int i = 2; i < 6; ++i) {
            saved[i] = covers.save(i) == Saved::Ok;
            covers.now += 20;  // past the pause
        }
        covers.files.failAt = 0;
        for (int i = 2; i < 6; ++i) CHECK(covers.here(i) || (!saved[i] && covers.gone(i)));
        for (int i = 1; i < 8; ++i) CHECK(covers.save(i) == Saved::Ok);
        for (int i = 1; i < 8; ++i) CHECK(covers.here(i));
        covers.start();
        for (int i = 1; i < 8; ++i) CHECK(covers.here(i));
    }
}

TEST(a_damaged_record_in_the_middle) {
    const size_t record = 46'592;
    for (const size_t at : {size_t{0}, size_t{5}, size_t{30}, size_t{40}, size_t{20'000}}) {
        Covers covers;
        for (int i = 1; i <= 4; ++i) covers.save(i);
        covers.part(0)[512 + record + at] ^= 0x40;  // in the second one
        covers.start();
        CHECK(covers.gone(2) && covers.here(1) && covers.here(3) && covers.here(4));
        CHECK(covers.saved->look(home, cover(2)) == Known::Missing);
        CHECK(covers.save(2) == Saved::Ok && covers.here(2));
        CHECK(covers.start().here(2) && covers.here(4));
        // It also happens while the app is open.
        const std::string last = covers.paths().back();
        covers.files.files.at(last).data.back() ^= 1;
        covers.files.files.at(last).data[covers.files.files.at(last).data.size() - 1000] ^= 1;
        CHECK(covers.gone(2) && covers.save(2) == Saved::Ok && covers.here(2));
    }
}

// The new one is the one that counts after a restart, also when only an earlier part than the damaged one's is open.
TEST(a_damaged_cover_is_saved_again_once) {
    Covers covers;
    covers.save(1, "1", From::All);
    covers.save(2);
    covers.save(3);
    CHECK(covers.paths().size() == 2);
    covers.part(1)[512 + 20'000] ^= 0x40;
    covers.start();
    CHECK(covers.gone(2) && covers.saved->look(home, cover(2)) == Known::Missing && covers.saved->saved(home, "snes") == 2);
    CHECK(covers.save(2, "1", From::All) == Saved::Ok);
    for (int i = 0; i < 2; ++i, covers.start()) CHECK(covers.here(1) && covers.here(2) && covers.here(3));
}

// When the app closes.
TEST(deleting_a_server_s_covers_has_an_end) {
    Covers covers;
    for (int i = 1; i <= 200; ++i) covers.save(i);
    CHECK(covers.paths().size() == 3);
    int asked = 0;
    CHECK(!covers.saved->remove_server(home, [&] { return ++asked < 3; }) && covers.paths().size() == 1);
    CHECK(!covers.saved->remove_all([] { return false; }) && covers.paths().size() == 1);
    CHECK(covers.saved->remove_server(home) && covers.paths().empty());
}

TEST(a_damaged_full_part) {
    // Its start: nobody knows what it is. Its list: the covers are looked up one by one.
    for (const bool start : {true, false}) {
        Covers covers;
        for (int i = 1; i <= 95; ++i) covers.save(i);
        std::string& data = covers.part(0);
        data[start ? 10 : data.size() - 1000] ^= 1;
        covers.start();
        CHECK(covers.gone(1) == start && covers.gone(80) == start && covers.here(95));
        CHECK(covers.save(1) == Saved::Ok && covers.start().here(1));
        CHECK(covers.paths().size() == (start ? 1u : 2u));
    }
}

TEST(an_empty_or_cut_file) {
    for (const size_t size : {size_t{0}, size_t{100}, size_t{512}, size_t{600}, size_t{46'000}, size_t{47'104}, size_t{50'000}, size_t{93'000}}) {
        Covers covers;
        for (int i = 1; i <= 2; ++i) covers.save(i);
        covers.part(0).resize(size);
        covers.start();
        CHECK(size >= 47'104 ? covers.here(1) : covers.gone(1));
        CHECK(covers.gone(2));
        for (int i = 1; i <= 3; ++i) CHECK(covers.save(i) == Saved::Ok);
        covers.start();
        for (int i = 1; i <= 3; ++i) CHECK(covers.here(i));
    }
    // While the app is open.
    Covers covers;
    for (int i = 1; i <= 2; ++i) covers.save(i);
    covers.part(0).resize(60'000);
    CHECK(covers.here(1) && covers.save(3) == Saved::Ok && covers.here(3) && covers.gone(2));
    CHECK(covers.start().here(1) && covers.here(3));
}

TEST(a_file_of_a_newer_app_stays) {
    Covers covers;
    covers.save(1);
    std::string& data = covers.part(0);
    // The same start with version 2 and its right sum.
    data[16] = 2;
    uint32_t crc = 0xffffffff;
    for (int i = 0; i < 28; ++i) {
        crc ^= static_cast<uint8_t>(data[i]);
        for (int bit = 0; bit < 8; ++bit) crc = crc & 1 ? crc >> 1 ^ 0xedb88320u : crc >> 1;
    }
    for (int i = 0; i < 4; ++i) data[28 + i] = static_cast<char>(~crc >> (8 * i));
    const std::string before = data;
    covers.start();
    CHECK(covers.gone(1) && covers.save(1) == Saved::Ok && covers.start().here(1));
    CHECK(covers.paths().size() == 2 && covers.part(0) == before);
}

TEST(the_player_deletes_the_files_meanwhile) {
    Covers covers;
    covers.save(1);
    covers.save(2);
    covers.files.files.clear();
    CHECK(covers.saved->look(home, cover(1)) == Known::Here);
    CHECK(covers.gone(1));
    CHECK(covers.saved->look(home, cover(2)) == Known::Missing);
    CHECK(covers.save(3) == Saved::Ok && covers.here(3) && covers.start().here(3));
    covers.files.files.clear();
    CHECK(covers.save(4) == Saved::Ok && covers.here(4) && covers.gone(3));
}

TEST(each_server_has_its_own) {
    Covers covers;
    covers.save(1);
    CHECK(covers.shown(cover(1), other).empty());
    CHECK(covers.saved->save(other, cover(1), picture(9), From::Browsing) == Saved::Ok);
    CHECK(covers.shown(cover(1), other) == picture(9) && covers.here(1));
    CHECK(covers.saved->remove_server(other));
    CHECK(covers.shown(cover(1), other).empty() && covers.here(1) && covers.paths().size() == 1);
}

TEST(room_stays_free) {
    Covers covers;
    covers.files.space = SavedCovers::room + 46'000;
    CHECK(covers.save(1) == Saved::NoRoom && covers.files.files.empty());
    covers.files.space = SavedCovers::room + 100'000;
    CHECK(covers.save(1) == Saved::Ok && covers.here(1));
    CHECK(covers.save(2) == Saved::Ok && covers.save(3) == Saved::NoRoom);
    CHECK(covers.files.space >= SavedCovers::room);
    CHECK(covers.here(1) && covers.here(2));
}

TEST(a_stick_that_is_out) {
    Covers covers;
    covers.save(1);
    covers.start();
    covers.files.losePowerAt = covers.files.calls + 1;
    covers.files.unflushedKept = 0;
    CHECK(!covers.saved->read_on(home, "snes"));
    CHECK(covers.saved->look(home, cover(1)) == Known::Away);
    // It isn't asked again for every cover.
    const int calls = covers.files.calls;
    CHECK(covers.save(2) == Saved::Failed && !covers.saved->read_on(home, "snes") && covers.files.calls == calls);
    covers.files.restart();
    covers.now += SavedCovers::pauseSeconds;
    CHECK(covers.here(1) && covers.save(2) == Saved::Ok);
    // Out while a cover is read: it is still known afterwards.
    std::string found;
    covers.files.failAt = covers.files.calls + 1;
    CHECK(covers.saved->read(home, cover(1), found) == Read::Failed && found.empty());
    CHECK(covers.saved->look(home, cover(1)) == Known::Away);
    covers.now += SavedCovers::pauseSeconds;
    CHECK(covers.here(1));
}

TEST(a_stick_that_only_reads) {
    Covers covers;
    covers.save(1);
    covers.files.before = [&](std::string_view call, const std::string&) {
        if (call == "append") covers.files.failAt = covers.files.calls + 1;
    };
    CHECK(covers.save(2) == Saved::Failed);
    CHECK(covers.here(1));  // it still shows what is there
    const int calls = covers.files.calls;
    CHECK(covers.save(3) == Saved::Failed && covers.files.calls == calls);
}

TEST(delete_takes_only_its_own_files) {
    Covers covers;
    covers.save(1);
    covers.saved->save(other, cover(1), picture(1), From::All);
    const uint64_t both = covers.saved->used();
    CHECK(both == 2 * (512 + 46'592));
    CHECK(covers.start().saved->count() && covers.saved->used() == both);
    const std::string mine = covers.paths()[0];
    for (const std::string& path : {folder + "/holiday.jpg", folder + "/mine/x.covers", mine.substr(0, mine.rfind('/')) + "/notes.txt"})
        covers.files.write_atomic(path, "x");
    CHECK(covers.saved->count() && covers.saved->used() == both);
    CHECK(covers.saved->remove_all());
    CHECK(covers.paths().size() == 3 && covers.saved->used() == 0 && covers.gone(1));
    CHECK(covers.save(1) == Saved::Ok && covers.here(1));
    // One that can't be deleted is told.
    covers.files.before = [&](std::string_view call, const std::string&) {
        if (call == "remove") covers.files.failAt = covers.files.calls + 1;
    };
    CHECK(!covers.saved->remove_all() && covers.saved->used() != 0);
}

// With the PSP's own Files, while the queue writes a game between two covers, and lets go of all files when it stops.
TEST(on_the_psp_s_files) {
    Psp psp;
    psp.disk.put(data + "/x", "");
    const auto saved = [&] { return SavedCovers(*psp.files, folder, [] { return uint64_t{100}; }); };
    {
        SavedCovers covers = saved();
        for (int i = 1; i <= 100; ++i) {
            CHECK(psp.files->append("ms0:/game", "part of a game"));
            CHECK(covers.save(home, cover(i), picture(i), From::All) == Saved::Ok);
            if (i % 10 == 0) psp.files->drop();
        }
    }
    psp.restart();
    SavedCovers covers = saved();
    while (covers.read_on(home, "snes")) {}
    std::string found;
    for (int i = 1; i <= 100; ++i) CHECK(covers.read(home, cover(i), found) == Read::Ok && found == picture(i));
    CHECK(covers.count() && covers.used() > 100 * usual && covers.remove_all() && covers.used() == 0);
    std::vector<std::string> names;
    CHECK(psp.files->list(folder, names) != FileResult::Failed && names.empty());
}

// Consoles with thousands of covers. The small pictures only make the test quick: a part ends at 200 covers.
TEST(the_memory_of_the_index) {
    for (const int games : {1000, 7'200, 10'000, 29'700}) {
        Covers covers;
        for (int i = 1; i <= games; ++i) CHECK(covers.saved->save(home, cover(i), picture(i, 100), From::All) == Saved::Ok);
        covers.start();
        const auto begun = std::chrono::steady_clock::now();
        int steps = 0;
        covers.files.calls = 0;
        while (covers.saved->read_on(home, "snes")) ++steps;
        const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begun).count();
        std::printf("%d covers: %zu bytes of memory, %d steps, %d calls, %lld ms on the PC\n", games, covers.saved->index_bytes(), steps,
                    covers.files.calls, static_cast<long long>(took));
        CHECK(covers.saved->index_bytes() < static_cast<size_t>(games) * 16 + 4096);
        for (int i = 1; i <= games; i += 97) CHECK(covers.shown(cover(i)) == picture(i, 100));
    }
}

TEST_MAIN
