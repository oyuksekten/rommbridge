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

void damage_every_byte(bool allPaused) {
    Entries three;
    three.push_back(entry(1, rb::State::Waiting, 2));
    three.push_back(entry(2, rb::State::Paused, 1));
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
TEST(one_damaged_byte_never_starts_a_paused_queue) { damage_every_byte(true); }

TEST_MAIN
