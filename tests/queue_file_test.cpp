#include "../core/source/queue_file.hpp"
#include "check.hpp"

#include <array>
#include <string>
#include <vector>

using rb::Entries;
using rb::Loaded;

namespace {

std::unique_ptr<rb::Entry> entry(int id, rb::State state, size_t files) {
    auto made = std::make_unique<rb::Entry>();
    rb::Item& item = made->item;
    item.id = std::to_string(id);
    item.rom = {id, "Game " + item.id, "snes", "/cover", {}};
    item.state = state;
    item.reason = "A reason";
    item.origin = "http://romm.example:80";
    for (size_t i = 0; i < files; ++i) {
        const std::string name = "g" + item.id + std::to_string(i) + ".sfc";
        const rb::RomFile file{id * 10 + static_cast<int>(i), name, "disc", "game", 1000, "2026-01-01", "aa", "bb", false};
        item.place.files.push_back({file, {"/dev_hdd0/ROMS/snes", name, rb::Check::RomHash}});
        made->parts.push_back({500, "hash", "\"v1\"", false, false});
    }
    return made;
}

// An item with a zip to unpack, one plain file, and what became of them.
std::unique_ptr<rb::Entry> zip_entry(int id) {
    auto made = entry(id, rb::State::NeedsAttention, 2);
    made->stage = rb::Stage::Placing;
    for (rb::Part& part : made->parts) part = {.position = 1000, .checked = true};
    rb::Place& zip = made->item.place.files[0].second;
    zip.check = rb::Check::SizeOnly;
    zip.gameFolder = "/dev_hdd0/ps3gba/roms";
    made->parts[0].again = true;
    made->games = made->item.place.files;
    made->gameParts = made->parts;
    made->games.push_back({{0, "a.gb", "", "", 50, "", "", "", false}, {zip.gameFolder, "a.gb", rb::Check::SizeOnly}});
    made->gameParts.push_back({.position = 50, .checked = true, .hadOld = true});
    return made;
}

void damage_every_byte(bool allPaused, bool zip = false) {
    Entries three;
    three.push_back(entry(1, rb::State::Waiting, 2));
    three.push_back(zip ? zip_entry(2) : entry(2, rb::State::Paused, 1));
    three.push_back(entry(3, rb::State::NeedsAttention, 3));
    const std::string good = rb::to_text(three, allPaused);
    // Both without "end\n".
    const size_t records = rb::to_text({}, allPaused).size() - 4, startOfOne = rb::to_text({}, false).size() - 4;
    const size_t pauseLine = good.find('\n') + 1;

    std::array<std::string, 3> alone;
    std::array<size_t, 3> ends;
    size_t end = records;
    for (size_t i = 0; i < 3; ++i) {
        Entries one;
        one.push_back(std::make_unique<rb::Entry>(*three[i]));
        alone[i] = rb::to_text(one, false);
        ends[i] = end += alone[i].size() - startOfOne - 4;
    }
    CHECK(end + 4 == good.size());

    int wrong = 0;
    const auto look = [&](size_t at, const std::string& text) {
        Entries found;
        bool paused = false;
        const Loaded loaded = rb::from_text(text, found, paused);
        bool fine = true;
        size_t next = 0;
        for (size_t i = 0; i < 3; ++i) {
            bool there = false;
            if (next < found.size()) {
                Entries one;
                one.push_back(std::make_unique<rb::Entry>(*found[next]));
                there = rb::to_text(one, false) == alone[i];
            }
            next += there;
            const bool damaged = at < ends[i] && at >= (i == 0 ? records : ends[i - 1]);
            // The start of the file belongs to no item. Without it nothing is read, and the file is set aside whole.
            const bool noStart = at < records && loaded == Loaded::None;
            fine = fine && (there || damaged || noStart);
        }
        fine = fine && next == found.size() && (found.size() == 3 || loaded != Loaded::All);
        // Never unpaused by damage. A lost pause is reported.
        const bool pauseLost = at >= pauseLine && at < records && loaded == Loaded::SomeLost && paused;
        fine = fine && (paused == allPaused || pauseLost || loaded == Loaded::None);
        fine = fine && (at < pauseLine || loaded != Loaded::None);
        if (!fine && ++wrong <= 5) std::printf("  byte %zu: %s\n", at, text.substr(at < 20 ? 0 : at - 20, 40).c_str());
    };
    for (size_t at = 0; at < good.size(); ++at) {
        std::string values("\0\n\t 01\\\xff", 8);
        for (int bit = 0; bit < 8; ++bit) values += static_cast<char>(good[at] ^ (1 << bit));
        for (const char value : values) {
            std::string text = good;
            text[at] = value;
            if (text != good) look(at, text);
        }
        look(at, std::string(good).erase(at, 1));
    }
    if (wrong > 0) std::printf("  %d damaged files were read wrongly\n", wrong);
    CHECK(wrong == 0);
}

}  // namespace

TEST(one_damaged_byte_costs_at_most_its_own_item) { damage_every_byte(false); }
TEST(one_damaged_byte_beside_or_in_a_zips_record) { damage_every_byte(false, true); }

TEST(what_is_known_of_a_zip_survives) {
    Entries one;
    one.push_back(zip_entry(1));
    const std::string text = rb::to_text(one, false);
    Entries found;
    bool paused = true;
    CHECK(rb::from_text(text, found, paused) == Loaded::All && found.size() == 1 && rb::to_text(found, false) == text);
    const rb::Entry& read = *found.at(0);
    CHECK(read.games.size() == 3 && read.gameParts.at(2).hadOld && read.parts.at(0).again && !read.parts.at(1).again);
    CHECK(rb::is_unpacked(read.item.place.files.at(0).second) && read.item.place.files.at(0).second.check == rb::Check::SizeOnly);
    CHECK(!rb::is_unpacked(read.item.place.files.at(1).second) && read.games.at(2).second.name == "a.gb");

    const auto refused = [&](auto change) {
        Entries wrong;
        wrong.push_back(zip_entry(1));
        change(*wrong[0]);
        return rb::from_text(rb::to_text(wrong, false), found, paused) == Loaded::SomeLost && found.empty();
    };
    CHECK(refused([](rb::Entry& e) { e.games[2].second.name = "../a.gb"; }));
    CHECK(refused([](rb::Entry& e) { e.games[2].second.name = e.games[1].second.name, e.games[2].second.folder = e.games[1].second.folder; }));
    CHECK(refused([](rb::Entry& e) { e.games.clear(), e.gameParts.clear(); }));
    CHECK(refused([](rb::Entry& e) { e.gameParts[2] = {}; }));
    CHECK(refused([](rb::Entry& e) { e.parts[0] = {}; }));
    CHECK(refused([](rb::Entry& e) { e.item.place.files[0].second.gameFolder = "/dev_hdd0/../x"; }));
    // Only a finished game's zip can be gone.
    const auto finished = [](rb::Entry& e) { e.stage = rb::Stage::Placed, e.parts[0] = {}; };
    CHECK(!refused(finished) && found.size() == 1);
}

TEST(one_damaged_byte_never_starts_a_paused_queue) { damage_every_byte(true); }

TEST(replaced_files) {
    for (const bool zip : {false, true}) {
        Entries one;
        one.push_back(zip ? zip_entry(1) : entry(1, rb::State::Ready, 2));
        one[0]->item.state = rb::State::Ready;
        one[0]->stage = rb::Stage::Placed;
        for (rb::Part& part : one[0]->parts) part = {.position = 1000, .checked = true};
        const std::string before = rb::to_text(one, false);
        std::vector<rb::Part>& parts = zip ? one[0]->gameParts : one[0]->parts;
        parts[0].replaced = true;
        Entries found;
        bool paused = true;
        CHECK(rb::from_text(rb::to_text(one, false), found, paused) == Loaded::All && found.size() == 1);
        const std::vector<rb::Part>& read = zip ? found.at(0)->gameParts : found.at(0)->parts;
        CHECK(read.at(0).replaced && !read.at(1).replaced);
        // Without such a file the text is as it was in the version before.
        parts[0].replaced = false;
        CHECK(rb::to_text(one, false) == before && rb::from_text(before, found, paused) == Loaded::All);
    }
}

TEST_MAIN
