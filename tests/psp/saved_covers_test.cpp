// The covers on the memory stick: they come back whole or not at all, whatever happens to the files.
#include "check.hpp"
#include "memory_files.hpp"
#include "../short_memory.hpp"
#include "stick_files.hpp"
#include "../../core/source/saved_covers.hpp"
#include "../../core/source/text.hpp"
#include "rb/sha1.hpp"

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
constexpr size_t usual = 46'136;  // large, so that a few fill a part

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
        return save_to(home, cover(number, version), picture(number), from);
    }
    // As the app does it: the console is read before.
    Saved save_to(const std::string& origin, const CoverName& name, const std::string& file, From from) {
        read_all(origin, name.console);
        return saved->save(origin, name, file, from);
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

// The right checksum for a head that a test has changed.
void set_sum(std::string& data, size_t head = 0) {
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i < 28; ++i) {
        crc ^= static_cast<uint8_t>(data[head + i]);
        for (int bit = 0; bit < 8; ++bit) crc = crc & 1 ? crc >> 1 ^ 0xedb88320u : crc >> 1;
    }
    for (size_t i = 0; i < 4; ++i) data[head + 28 + i] = static_cast<char>(~crc >> (8 * i));
}
// As another version of the app has written it.
void set_version(std::string& part, char version) {
    part[16] = version;
    set_sum(part);
}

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

// The part that goes on has no list yet, so every head in it is read. Who waits for one of the first doesn't wait for all.
TEST(a_cover_is_here_before_all_are_known) {
    Covers covers;
    covers.read_all();
    const auto small = [](int number) { return picture(number, 9'000); };
    for (int i = 1; i <= 150; ++i) CHECK(covers.saved->save(home, cover(i), small(i), From::Browsing) == Saved::Ok);
    CHECK(covers.saved->save(home, cover(2, "2"), small(200), From::Browsing) == Saved::Ok);  // another picture for the second
    covers.start();
    int reads = 0;
    covers.files.before = [&](std::string_view call, const std::string&) { reads += call == "read"; };
    std::string found;
    const auto steps_until = [&](int number) {
        while (covers.saved->look(home, cover(number)) == Known::Unread && covers.saved->read_on(home, "snes")) {}
        return covers.saved->look(home, cover(number)) == Known::Here && covers.saved->read(home, cover(number), found) == Read::Ok && found == small(number);
    };
    CHECK(steps_until(3) && reads <= 20);
    // This one was replaced later, and it is still the right picture for its name.
    CHECK(steps_until(2) && covers.saved->look(home, cover(2, "2")) == Known::Unread && reads <= 21);
    std::vector<std::optional<std::string>> more;
    CHECK(covers.saved->read_near(home, cover(5), found, {cover(6).path, cover(140).path}, more) == Read::Ok && found == small(5) && more[0] == small(6) && !more[1]);
    CHECK(steps_until(100) && reads > 100 && reads < 130);
    // One that is damaged then isn't given again, and all others are as ever.
    std::string& part = covers.part(0);
    part[part.find(small(50)) + 9] ^= 1;
    CHECK(covers.saved->look(home, cover(50)) == Known::Here && covers.saved->read(home, cover(50), found) == Read::Failed);
    CHECK(covers.saved->look(home, cover(50)) == Known::Unread);
    covers.read_all();
    CHECK(covers.saved->look(home, cover(50)) == Known::Missing && covers.saved->look(home, cover(2)) == Known::Missing && covers.gone(151));
    CHECK(covers.shown(cover(2, "2")) == small(200));
    for (const int number : {1, 3, 49, 51, 150}) CHECK(covers.shown(cover(number)) == small(number));
    CHECK(covers.saved->saved(home, "snes") == 149);
    CHECK(covers.saved->save(home, cover(50), small(50), From::Browsing) == Saved::Ok && covers.shown(cover(50)) == small(50) && covers.paths().size() == 1);
}

// The stick goes away between two steps, or a file does.
TEST(a_look_that_is_cut) {
    for (const bool gone : {true, false}) {
        Covers covers;
        covers.read_all();
        const auto small = [](int number) { return picture(number, 9'000); };
        for (int i = 1; i <= 100; ++i) CHECK(covers.saved->save(home, cover(i), small(i), From::Browsing) == Saved::Ok);
        covers.start();
        for (int i = 0; i < 4; ++i) covers.saved->read_on(home, "snes");
        CHECK(covers.saved->look(home, cover(3)) == Known::Here && covers.saved->look(home, cover(90)) == Known::Unread);
        if (gone) covers.files.files.clear();
        else covers.files.losePowerAt = covers.files.calls + 1;
        std::string found;
        CHECK(covers.saved->read(home, cover(3), found) == Read::Failed && covers.saved->look(home, cover(3)) != Known::Here);
        covers.read_all();
        if (gone) CHECK(covers.gone(3) && covers.gone(90) && covers.saved->save(home, cover(3), small(3), From::Browsing) == Saved::Ok);
        covers.files.restart();
        covers.now += SavedCovers::pauseSeconds;
        CHECK(covers.shown(cover(3)) == small(3));
        if (!gone) CHECK(covers.saved->saved(home, "snes") == 100);
    }
}

// With one call for the drive. A damaged one, one without a picture, one of another part and one that isn't there have to be read alone.
TEST(covers_come_with_one_that_is_near) {
    Covers covers;
    const auto small = [](int number) { return picture(number, 9'000 + static_cast<size_t>(number)); };
    covers.read_all();
    for (int i = 1; i <= 230; ++i) CHECK(covers.saved->save(home, cover(i), i == 7 ? "" : small(i), From::All) == Saved::Ok);
    covers.start().read_all();
    int reads = 0;
    covers.files.before = [&](std::string_view call, const std::string&) { reads += call == "read"; };
    const auto near = [&](int number, const std::vector<int>& others) {
        std::vector<std::string> paths;
        for (const int other : others) paths.push_back(cover(other).path);
        std::string one;
        std::vector<std::optional<std::string>> more;
        reads = 0;
        CHECK(covers.saved->read_near(home, cover(number), one, paths, more) == Read::Ok && one == small(number) && more.size() == others.size());
        std::vector<int> came;
        for (size_t i = 0; i < more.size(); ++i)
            if (more[i]) CHECK(*more[i] == small(others[i])), came.push_back(others[i]);
        return came;
    };
    CHECK(near(4, {5, 6, 7, 8, 9, 10, 11, 12}) == (std::vector{5, 6, 8, 9, 10}) && reads == 1);
    CHECK(near(20, {19, 18, 21, 300}) == (std::vector{19, 18, 21}) && reads == 1);
    CHECK(near(200, {201, 100, 1}).empty() && reads == 1);
    CHECK(near(3, {}).empty() && reads == 1);
    std::string& part = covers.part(0);
    part[part.find(small(5)) + 100] ^= 1;
    CHECK(near(4, {5, 6}) == std::vector{6} && reads == 1);
    std::string one;
    std::vector<std::optional<std::string>> more;
    CHECK(covers.saved->read_near(home, cover(5), one, {cover(6).path}, more) == Read::Failed && one.empty());
    CHECK(covers.saved->look(home, cover(5)) == Known::Missing);
    CHECK(covers.saved->read_near(home, cover(7), one, {cover(8).path}, more) == Read::None);
}

TEST(a_game_without_a_picture_is_known) {
    Covers covers;
    CHECK(covers.save_to(home, cover(1), "", From::Browsing) == Saved::Ok);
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
    CHECK(covers.save_to(home, cover(1), "abc", From::All) == Saved::Ok);
    const std::string& data = covers.part(0);
    CHECK(data.size() == 1024);
    CHECK(data.substr(0, 8) == std::string("RBCV\1\0\0\0", 8));
    CHECK(data.substr(8, 16) == std::string("\1\0\0\0\0\0\0\0\2\0\0\0\0\0\0\0", 16));  // from "all", version 2
    CHECK(data.substr(512, 8) == std::string("RBCV\2\0\0\0", 8));
    CHECK(data.substr(512 + 20, 4) == std::string("\3\0\0\0", 4));
    CHECK(data.substr(512 + 24, 4) == std::string("\xc2\x41\x24\x35", 4));  // the crc32 of "abc", 0x352441c2
    CHECK(data.substr(512 + 32, 4) == std::string("abc\0", 4));
}

// What the app of 8210f20 made of the same covers, as a hash of all names and bytes. The players' sticks have such files, so a
// change here means that their covers are lost.
TEST(the_files_are_those_of_before) {
    Covers covers;
    const auto all_files = [&] {
        rb::Sha1 hash;
        for (const auto& [path, file] : covers.files.files) {
            hash.add(path.data(), path.size());
            hash.add(file.data.data(), file.data.size());
        }
        const auto done = hash.done();
        return std::to_string(covers.files.files.size()) + " " + rb::hex(done.data(), done.size());
    };
    // A part that is full by its size, one that is full by its number of covers, covers without a picture, both kinds of parts.
    for (int i = 1; i <= 100; ++i) CHECK(covers.save(i) == Saved::Ok);
    for (int i = 1; i <= 230; ++i)
        CHECK(covers.save_to(home, cover(i, "1", "nes"), i % 7 == 0 ? "" : picture(i, 700 + static_cast<size_t>(i) * 13), From::All) == Saved::Ok);
    covers.save(101, "1", From::All);
    covers.start();
    // Changed ones, a damaged one, and a part that is worn and goes.
    for (int i = 1; i <= 80; ++i) CHECK(covers.save(i, "2") == Saved::Ok);
    covers.saved->spoiled(home, cover(100));
    covers.save(100);
    covers.save_to(other, cover(7), picture(7, 3'000), From::Browsing);
    CHECK(all_files() == "6 e71f3f69dd36ddb04e51bb638c59a414c1bbbe43");
    // The end of a part is cut, and it goes on in another one.
    for (auto& [path, file] : covers.files.files)
        if (path.ends_with("-3.covers")) file.data.resize(file.data.size() - 700);
    covers.start();
    for (int i = 102; i <= 104; ++i) covers.save(i, "1", i == 103 ? From::All : From::Browsing);
    CHECK(all_files() == "7 55da03918bef90de8ecdec2846c5ff0b5eee406c");
    for (int i = 0; i < 2; ++i, covers.start()) CHECK(covers.here(1, "2") && covers.here(95) && covers.gone(101) && covers.here(103));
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
        CHECK(covers.save_to(home, cover(number, "1", console), picture(number), From::Browsing) == Saved::Ok);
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
    CHECK(covers.here(1) && covers.save(3) == Saved::Failed && covers.save(3) == Saved::Ok && covers.here(3) && covers.gone(2));
    CHECK(covers.start().here(1) && covers.here(3));
}

TEST(a_file_of_a_newer_app_stays) {
    Covers covers;
    covers.save(1);
    set_version(covers.part(0), 3);
    const std::string before = covers.part(0);
    covers.start();
    CHECK(covers.gone(1) && covers.save(1) == Saved::Ok && covers.start().here(1));
    while (covers.saved->remove_old()) {}
    CHECK(covers.paths().size() == 2 && covers.part(0) == before);
}

// ---- Parts from before the covers were compressed

TEST(old_parts_are_not_shown_and_go_one_by_one) {
    Covers covers;
    for (int i = 1; i <= 200; ++i) covers.save(i);  // three parts
    covers.save_to(home, cover(1, "1", "nes"), picture(1), From::All);
    covers.save_to(other, cover(1), picture(1), From::Browsing);
    for (const std::string& path : covers.paths()) set_version(covers.files.files.at(path).data, 1);
    covers.start();
    CHECK(covers.saved->count());
    const uint64_t before = covers.saved->used();
    // What is read of the console finds no cover and deletes nothing.
    for (int i = 1; i <= 200; ++i) CHECK(covers.gone(i));
    CHECK(covers.paths().size() == 5 && covers.saved->saved(home, "snes") == 0);
    // New ones come beside them, and both kinds count.
    CHECK(covers.save(1) == Saved::Ok && covers.save(2) == Saved::Ok && covers.here(1) && covers.paths().size() == 6);
    CHECK(covers.saved->used() == before + 512 + 2 * 46'592 && covers.saved->saved(home, "snes") == 2);
    // Each call deletes one at most, also of consoles and servers that nobody opens.
    size_t parts = 6;
    for (int calls = 0; covers.saved->remove_old(); ++calls) {
        CHECK(covers.paths().size() + 1 >= parts && calls < 20);
        parts = covers.paths().size();
        CHECK(covers.here(1) && covers.here(2));
    }
    CHECK(covers.paths().size() == 1 && covers.saved->used() == 512 + 2 * 46'592);
    CHECK(covers.save(3) == Saved::Ok);
    for (int i = 0; i < 2; ++i, covers.start()) CHECK(covers.here(1) && covers.here(2) && covers.here(3) && covers.gone(4));
    // It is over for this start of the app: nothing is read again and again.
    while (covers.saved->remove_old()) {}
    const int calls = covers.files.calls;
    CHECK(!covers.saved->remove_old() && covers.files.calls == calls);
}

TEST(old_parts_that_go_while_a_console_is_read) {
    for (int steps = 0; steps < 6; ++steps) {
        Covers covers;
        for (int i = 1; i <= 200; ++i) covers.save(i);
        const auto paths = covers.paths();
        for (size_t i = 0; i < 2; ++i) set_version(covers.files.files.at(paths[i]).data, 1);
        covers.start();
        for (int i = 0; i < steps; ++i) covers.saved->read_on(home, "snes");
        while (covers.saved->remove_old()) {}
        CHECK(covers.paths().size() == 1 && covers.here(200) && covers.gone(1));
        CHECK(covers.save(1) == Saved::Ok && covers.here(1) && covers.start().here(1) && covers.here(200));
    }
}

TEST(old_parts_on_a_stick_with_problems) {
    // Out: it goes on when the stick is back.
    Covers covers;
    covers.save(1);
    set_version(covers.part(0), 1);
    covers.start();
    covers.files.failAt = covers.files.calls + 1;
    CHECK(!covers.saved->remove_old() && covers.paths().size() == 1);
    const int calls = covers.files.calls;
    CHECK(!covers.saved->remove_old() && covers.files.calls == calls);
    covers.now += SavedCovers::pauseSeconds;
    while (covers.saved->remove_old()) {}
    CHECK(covers.paths().empty());
    // One that can't be deleted isn't tried for ever.
    covers.save(1);
    set_version(covers.part(0), 1);
    covers.start();
    covers.files.before = [&](std::string_view call, const std::string&) {
        if (call == "remove") covers.files.failAt = covers.files.calls + 1;
    };
    int tries = 0;
    while (covers.saved->remove_old()) CHECK(++tries < 10);
    CHECK(covers.paths().size() == 1 && covers.gone(1));
    // The next start of the app does.
    covers.files.before = nullptr;
    covers.start();
    while (covers.saved->remove_old()) {}
    CHECK(covers.paths().empty());
}

// One file that can never be read is no stick that is out: all else goes on.
TEST(an_old_part_that_can_not_be_read) {
    for (const std::string_view broken : {"read", "size", "list"}) {
        Covers covers;
        covers.save_to(other, cover(1), picture(1), From::Browsing);
        const std::string server = covers.paths()[0].substr(0, covers.paths()[0].rfind('/'));
        for (const char* console : {"gb", "nes", "snes", "psx"}) covers.save_to(home, cover(1, "1", console), picture(1), From::Browsing);
        std::string bad;
        for (const std::string& path : covers.paths()) {
            if (path.contains("/snes-") && !path.starts_with(server)) continue;
            set_version(covers.files.files.at(path).data, 1);
            if (path.contains("/nes-")) bad = path;
        }
        if (broken == "list") bad = server;
        covers.start();
        covers.files.before = [&](std::string_view call, const std::string& path) {
            if (call == broken && path == bad) covers.files.failAt = covers.files.calls + 1;
        };
        for (int calls = 0; covers.saved->remove_old(); ++calls) {
            CHECK(calls < 20);
            CHECK(covers.here(1));
        }
        CHECK(covers.here(1) && covers.save(2) == Saved::Ok && covers.here(2));
        CHECK(covers.paths().size() == 2);  // the one that is shown, and the one that can't be read
        const int calls = covers.files.calls;
        CHECK(!covers.saved->remove_old() && covers.files.calls == calls);
        // The next start of the app tries it again.
        covers.files.before = nullptr;
        covers.start();
        while (covers.saved->remove_old()) {}
        CHECK(covers.paths().size() == 1 && covers.here(1) && covers.here(2));
    }
}

// The stick goes while a part is looked at: that part is looked at again when it is back.
TEST(the_stick_goes_while_old_parts_are_looked_at) {
    Covers covers;
    covers.save(1);
    set_version(covers.part(0), 1);
    covers.start();
    covers.files.before = [&](std::string_view call, const std::string&) {
        if (call == "read") covers.files.losePowerAt = covers.files.calls + 1;
    };
    CHECK(!covers.saved->remove_old() && covers.saved->look(home, cover(1)) == Known::Away);
    covers.files.before = nullptr;
    covers.files.restart();
    covers.now += SavedCovers::pauseSeconds;
    while (covers.saved->remove_old()) {}
    CHECK(covers.paths().empty());
}

// ---- What a cover takes

TEST(small_covers) {
    Covers covers;
    const auto small = [](int i) { return picture(i, 3'000 + static_cast<size_t>(i) * 97 % 20'000); };
    uint64_t all = 0;
    CHECK(covers.saved->usual_bytes() == SavedCovers::coverBytes);
    for (int i = 1; i <= 230; ++i) {
        CHECK(covers.save_to(home, cover(i), small(i), From::Browsing) == Saved::Ok);
        all += (small(i).size() + 32 + 511) / 512 * 512;
        if (i == 50) CHECK(covers.saved->usual_bytes() == SavedCovers::coverBytes);  // too few to tell
    }
    CHECK(covers.paths().size() == 2);
    for (int i = 0; i < 2; ++i, covers.start()) {
        for (int one = 1; one <= 230; ++one) CHECK(covers.shown(cover(one)) == small(one));
        const uint64_t usual = covers.saved->usual_bytes();
        CHECK(usual > all / 230 && usual < all / 230 * 5 / 4);  // on the safe side
    }
    // The largest one comes back too, and a larger one isn't taken.
    CHECK(covers.save_to(home, cover(300), picture(300, SavedCovers::longestPicture), From::All) == Saved::Ok);
    CHECK(covers.start().shown(cover(300)) == picture(300, SavedCovers::longestPicture));
    CHECK(covers.save_to(home, cover(301), picture(301, SavedCovers::longestPicture + 1), From::All) == Saved::TooLong);
}

// Games without a picture take 512 bytes each. They say nothing about what a picture takes.
TEST(what_a_cover_takes_without_those_that_have_none) {
    Covers covers;
    for (int i = 1; i <= 700; ++i)
        CHECK(covers.save_to(home, cover(i), i % 3 == 0 ? picture(i, 20'000) : "", From::Browsing) == Saved::Ok);
    CHECK(covers.paths().size() == 4);  // three of them with a list
    for (int i = 0; i < 2; ++i, covers.start()) {
        covers.read_all();
        const uint64_t usual = covers.saved->usual_bytes();
        CHECK(usual > 20'480 && usual < 20'480 * 5 / 4);
    }
    // Too few pictures to tell.
    Covers few;
    for (int i = 1; i <= 150; ++i) few.save_to(home, cover(i), i <= 50 ? picture(i, 20'000) : "", From::Browsing);
    CHECK(few.saved->usual_bytes() == SavedCovers::coverBytes);
}

// The number of covers at the head of a full part's list can't be right: the covers are looked up one by one.
TEST(a_wrong_count_in_a_list) {
    for (const uint32_t count : {uint32_t{0xffffffff}, uint32_t{0x01000000}, uint32_t{201}, uint32_t{5}, uint32_t{0}}) {
        Covers covers;
        for (int i = 1; i <= 230; ++i) covers.save_to(home, cover(i), picture(i, 5'000), From::Browsing);
        std::string& data = covers.part(0);
        const size_t head = data.rfind("RBCV");
        CHECK(data[head + 4] == 4);
        for (size_t i = 0; i < 4; ++i) data[head + 16 + i] = static_cast<char>(count >> (8 * i));
        set_sum(data, head);
        covers.start();
        for (int i = 1; i <= 230; ++i) CHECK(covers.shown(cover(i)) == picture(i, 5'000));
        const uint64_t usual = covers.saved->usual_bytes();
        CHECK(usual > 5'120 && usual < 5'120 * 5 / 4);
    }
}

// A length that can't be, with a right checksum of the head: nothing is taken for it, and the others stay.
TEST(a_wrong_length) {
    for (const uint32_t length : {uint32_t{SavedCovers::longestPicture + 1}, uint32_t{0x7fffffff}, uint32_t{0xffffffff}, uint32_t{60'000}}) {
        Covers covers;
        for (int i = 1; i <= 3; ++i) covers.save_to(home, cover(i), picture(i, 5'000), From::Browsing);
        covers.read_all();
        std::string& data = covers.part(0);
        const size_t head = 512 + 2 * 5'120;  // of the last one: there it goes past the end of the part
        for (int i = 0; i < 4; ++i) data[head + 20 + static_cast<size_t>(i)] = static_cast<char>(length >> (8 * i));
        set_sum(data, head);
        for (const bool restart : {false, true}) {
            if (restart) covers.start();
            {
                const ShortMemory noLargeBlock(0, 20'000);
                CHECK(covers.shown(cover(3)).empty());
            }
            CHECK(!ShortMemory::failed());
            CHECK(covers.shown(cover(1)) == picture(1, 5'000) && covers.shown(cover(2)) == picture(2, 5'000));
        }
        CHECK(covers.save_to(home, cover(3), picture(3, 5'000), From::Browsing) == Saved::Ok);
        CHECK(covers.start().shown(cover(3)) == picture(3, 5'000));
    }
}

// The part has room for so many bytes, but no cover has them.
TEST(a_length_that_no_cover_has) {
    Covers covers;
    covers.save_to(home, cover(1), picture(1, 5'000), From::Browsing);
    for (int i = 2; i <= 5; ++i) covers.save(i);
    covers.read_all();
    const uint32_t length = SavedCovers::longestPicture + 1;
    std::string& data = covers.part(0);
    for (size_t i = 0; i < 4; ++i) data[512 + 20 + i] = static_cast<char>(length >> (8 * i));
    set_sum(data, 512);
    {
        const ShortMemory noLargeBlock(0, 20'000);
        CHECK(covers.gone(1));
    }
    CHECK(!ShortMemory::failed());
    for (int i = 0; i < 2; ++i, covers.start()) {
        CHECK(covers.gone(1));
        for (int one = 2; one <= 5; ++one) CHECK(covers.here(one));
    }
}

TEST(every_byte_of_a_small_cover_counts) {
    Covers covers;
    for (int i = 1; i <= 3; ++i) covers.save_to(home, cover(i), picture(i, 700), From::Browsing);
    const std::string good = covers.part(0), first = covers.paths()[0];
    for (size_t at = 512; at < good.size(); ++at) {
        covers.part(0) = good;
        covers.part(0)[at] ^= 0x10;
        covers.start();
        for (int i = 1; i <= 3; ++i) {
            const std::string shown = covers.shown(cover(i));
            const size_t from = 512 + static_cast<size_t>(i - 1) * 1024;
            CHECK(shown == picture(i, 700) || (shown.empty() && at >= from && at < from + 32 + 700));
        }
    }
    for (size_t size = 0; size < good.size(); size += 37) {
        covers.files.files.clear();
        covers.files.write_atomic(first, good.substr(0, size));
        covers.start();
        for (int i = 1; i <= 3; ++i) CHECK(covers.shown(cover(i)) == (size >= 512 + static_cast<size_t>(i) * 1024 ? picture(i, 700) : ""));
    }
}

// Its checksum is right, and still it is no picture.
TEST(a_cover_that_can_not_be_unpacked) {
    Covers covers;
    covers.save(1);
    covers.save(2);
    CHECK(covers.here(1));
    covers.saved->spoiled(home, cover(1));
    CHECK(covers.saved->look(home, cover(1)) == Known::Missing && covers.here(2));
    covers.saved->spoiled(home, cover(9));
    CHECK(covers.save(1) == Saved::Ok);
    for (int i = 0; i < 2; ++i, covers.start()) CHECK(covers.here(1) && covers.here(2));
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
    CHECK(covers.save(4) == Saved::Failed && covers.save(4) == Saved::Ok && covers.here(4) && covers.gone(3));
}

TEST(each_server_has_its_own) {
    Covers covers;
    covers.save(1);
    CHECK(covers.shown(cover(1), other).empty());
    CHECK(covers.save_to(other, cover(1), picture(9), From::Browsing) == Saved::Ok);
    CHECK(covers.shown(cover(1), other) == picture(9) && covers.here(1));
    CHECK(covers.saved->remove_server(other));
    CHECK(covers.shown(cover(1), other).empty() && covers.here(1) && covers.paths().size() == 1);
}

TEST(room_stays_free) {
    Covers covers;
    covers.files.space = rb::spareBytes + 46'000;
    CHECK(covers.save(1) == Saved::NoRoom && covers.files.files.empty());
    covers.files.space = rb::spareBytes + 100'000;
    CHECK(covers.save(1) == Saved::Ok && covers.here(1));
    CHECK(covers.save(2) == Saved::Ok && covers.save(3) == Saved::NoRoom);
    CHECK(covers.files.space >= rb::spareBytes);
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
    covers.files.losePowerAt = covers.files.calls + 1;
    CHECK(covers.saved->read(home, cover(1), found) == Read::Failed && found.empty());
    CHECK(covers.saved->look(home, cover(1)) == Known::Away);
    covers.files.restart();
    covers.now += SavedCovers::pauseSeconds;
    CHECK(covers.here(1));
}

// One part can never be read: at its start, its size, or only further on. The stick isn't out, so all else goes on.
TEST(a_part_that_can_not_be_read) {
    for (const std::string_view broken : {"start", "size", "middle"}) {
        Covers covers;
        for (int i = 1; i <= 95; ++i) covers.save(i);  // two parts
        for (int i = 1; i <= 3; ++i) covers.save_to(home, cover(i, "1", "nes"), picture(i), From::Browsing);
        const std::string bad = covers.paths().at(2);
        CHECK(bad.ends_with("snes-2.covers"));
        const std::string before = covers.files.files.at(bad).data;
        covers.start();
        int reads = 0;
        covers.files.before = [&](std::string_view call, const std::string& path) {
            if (path != bad) return;
            CHECK(call == "read" || call == "size" || call == "remove");
            // The start is read first, and then its end for a list.
            reads += call == "read";
            if (broken == "size" ? call == "size" : call == "read" && (broken == "start" || reads > 1)) covers.files.failAt = covers.files.calls + 1;
        };
        for (int i = 0; i < 2; ++i) {
            reads = 0;
            CHECK(covers.here(1) && covers.here(80) && covers.gone(94));
            CHECK(covers.saved->look(home, cover(94)) == Known::Missing);
            CHECK(covers.shown(cover(2, "1", "nes")) == picture(2));
            // The rest is saved again, in a part of its own, which the next start goes on with.
            const int number = 95 + i;
            CHECK(covers.save(number) == Saved::Ok && covers.here(number) && covers.paths().size() == 4);
            CHECK(covers.files.files.at(bad).data == before);
            covers.start();
            reads = 0;
            CHECK(covers.here(number) && covers.here(1));
            covers.start();
        }
        // It can be read again: nothing is lost, and the later one of two counts.
        const auto fails = covers.files.before;
        covers.files.before = nullptr;
        covers.start();
        for (int i = 1; i <= 96; ++i) CHECK(covers.here(i));
        covers.files.before = fails;
        covers.start();
        reads = 0;
        CHECK(covers.here(1) && covers.saved->remove_all() && covers.paths().empty());
    }
}

// The stick is out for a moment while its parts are read, at any call. Whether it is back at once or later, all covers show.
TEST(a_stick_that_comes_back) {
    for (const bool atOnce : {true, false}) {
        for (int at = 1; at < 40; ++at) {
            Covers covers;
            for (int i = 1; i <= 95; ++i) covers.save(i);
            covers.start();
            const int call = covers.files.calls + at;
            (atOnce ? covers.files.failAt : covers.files.losePowerAt) = call;
            covers.read_all();
            covers.files.restart();
            covers.now += SavedCovers::pauseSeconds;
            CHECK(covers.here(1) && covers.here(80) && covers.here(95));
            if (covers.files.calls < call) break;
        }
    }
}

// It is asked whether the stick is there, says no, and is back when it could be asked again. No good cover is lost for that.
TEST(a_stick_that_comes_back_while_it_is_asked) {
    const auto out_at = [](Covers& covers, int at) {
        covers.files.before = [&covers, at, seen = 0, asks = false](std::string_view call, const std::string&) mutable {
            const bool fails = call == "free_bytes" ? asks : (call == "read" || call == "size") && ++seen == at;
            asks = fails && call != "free_bytes";
            if (fails) covers.files.failAt = covers.files.calls + 1;
        };
    };
    const auto back = [](Covers& covers) {
        covers.files.before = nullptr;
        covers.now += SavedCovers::pauseSeconds;
    };
    for (int at = 1; at < 12; ++at) {
        Covers covers;
        for (int i = 1; i <= 95; ++i) covers.save(i);  // two parts
        covers.start();
        out_at(covers, at);
        covers.read_all();
        back(covers);
        CHECK(covers.here(1) && covers.here(80) && covers.here(95));
    }
    // One cover is read.
    Covers covers;
    for (int i = 1; i <= 2; ++i) covers.save(i);
    out_at(covers, 1);
    std::string found;
    CHECK(covers.saved->read(home, cover(1), found) == Read::Failed && covers.saved->look(home, cover(1)) == Known::Away);
    back(covers);
    CHECK(covers.here(1));
    // One is added.
    out_at(covers, 1);
    CHECK(covers.saved->save(home, cover(3), picture(3), From::Browsing) == Saved::Failed && covers.saved->look(home, cover(1)) == Known::Away);
    back(covers);
    CHECK(covers.saved->look(home, cover(1)) == Known::Here && covers.save(3) == Saved::Ok);
    // Old parts are looked for: the same one is looked at again.
    for (const int at : {1, 2}) {
        set_version(covers.part(0), 1);
        covers.start();
        out_at(covers, at);
        CHECK(!covers.saved->remove_old() && covers.saved->look(home, cover(1)) == Known::Away);
        back(covers);
        while (covers.saved->remove_old()) {}
        CHECK(covers.paths().empty());
        covers.start().save(1);
    }
}

// Saving never reads a whole console in one go: that is read_on's, step by step, so that the app can stop in between.
TEST(saving_does_not_read_the_console) {
    Covers covers;
    for (int i = 1; i <= 95; ++i) covers.save(i);
    covers.start();
    int reads = 0;
    covers.files.before = [&](std::string_view call, const std::string&) { reads += call == "read" || call == "list"; };
    CHECK(covers.saved->save(home, cover(96), picture(96), From::Browsing) == Saved::Failed && reads == 0);
    CHECK(covers.save(96) == Saved::Ok);
    // Another program has changed the open part.
    covers.files.files.at(covers.paths().back()).data += "x";
    reads = 0;
    CHECK(covers.saved->save(home, cover(97), picture(97), From::Browsing) == Saved::Failed && reads == 0);
    CHECK(covers.saved->look(home, cover(1)) == Known::Unread);
    CHECK(covers.save(97) == Saved::Ok && covers.here(97) && covers.here(96) && covers.here(1));
}

// Only this one can't be read, though the part is known.
TEST(a_cover_that_can_not_be_read) {
    Covers covers;
    for (int i = 1; i <= 3; ++i) covers.save(i);
    covers.read_all();
    bool broken = false;
    covers.files.before = [&](std::string_view call, const std::string&) {
        if (call == "read" && broken) covers.files.failAt = covers.files.calls + 1;
    };
    broken = true;
    CHECK(covers.gone(2));
    broken = false;
    CHECK(covers.saved->look(home, cover(2)) == Known::Missing && covers.here(1) && covers.here(3));
    CHECK(covers.save(2) == Saved::Ok && covers.here(2) && covers.start().here(2));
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
    covers.save_to(other, cover(1), picture(1), From::All);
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
        while (covers.read_on(home, "snes")) {}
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
        for (int i = 1; i <= games; ++i) CHECK(covers.save_to(home, cover(i), picture(i, 100), From::All) == Saved::Ok);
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
