#include "../core/source/same_ids.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/batch.hpp"
#include "roms.hpp"

#include <set>
#include <string>
#include <vector>

using rb::BatchPlan;
using rb::Item;
using rb::Rom;
using rb::RomFile;
using rb::State;
using Names = std::vector<std::string>;

namespace {

constexpr uint64_t spare = 1ull << 30, huge = ~0ull;
const std::string snes = "/dev_hdd0/ROMS/snes/";

RomFile sized(std::string name, uint64_t size) {
    RomFile result = file(std::move(name));
    result.size = size;
    return result;
}
Rom rom(int id, std::vector<RomFile> files, const std::string& slug = "snes") {
    return {id, "Game " + std::to_string(id), slug, "", std::move(files)};
}
Rom game(int id, uint64_t size = 1000) { return rom(id, {sized("game" + std::to_string(id) + ".sfc", size)}); }
Item queued(const Rom& of, State state, uint64_t done = 0) {
    Item item;
    item.id = std::to_string(of.id);
    item.rom = of;
    item.place = rb::place(of, {});
    item.state = state;
    item.done = done;
    for (const auto& [from, to] : item.place.files) item.total += from.size;
    return item;
}

void put(MemoryFiles& files, const std::string& path) { files.files[path] = {"old", 3, true}; }

Names names(const std::vector<Rom>& roms) {
    Names result;
    for (const Rom& one : roms) result.push_back(one.name);
    return result;
}
Names names(const std::vector<Item>& items) {
    Names result;
    for (const Item& item : items) result.push_back(item.rom.name);
    return result;
}

// Plans, and checks what holds for every batch: only looks, each path once, and every game ends in one place.
BatchPlan plan(const std::vector<Rom>& roms, MemoryFiles& files, const std::vector<Item>& queue = {},
               bool replace = false) {
    std::set<std::string> looked;
    files.before = [&](std::string_view call, const std::string& path) {
        CHECK(call == "size" || call == "exists" || call == "list" || call == "free_bytes");
        CHECK(looked.insert(path).second);
    };
    const BatchPlan result = rb::plan_batch(roms, {}, files, queue, replace);
    files.before = nullptr;

    std::multiset<std::string> ended, chosen;
    for (const Names& some : {names(result.start), names(result.existing), names(result.noSpace), result.nameClash})
        ended.insert(some.begin(), some.end());
    for (const auto& [one, why] : result.unsupported) {
        ended.insert(one.name);
        CHECK(!why.empty());
    }
    std::set<int> seen;
    for (const Rom& one : roms) {
        if (!seen.insert(one.id).second) continue;
        bool dropped = false;
        for (const Item& item : queue)
            dropped = dropped || (item.id == std::to_string(one.id) && item.state != State::Ready &&
                                  item.state != State::NeedsAttention);
        if (!dropped) chosen.insert(one.name);
    }
    CHECK(ended == chosen);
    uint64_t bytes = 0;
    for (const Item& item : result.start) bytes += item.total;
    CHECK(result.bytes == bytes);
    return result;
}
std::string refusal(const Rom& one) {
    MemoryFiles files;
    const BatchPlan result = plan({one}, files);
    return result.unsupported.size() == 1 ? result.unsupported[0].second : "";
}

}  // namespace

TEST(a_new_game_becomes_a_waiting_item) {
    MemoryFiles files;
    const Rom one = rom(7, {sized("a.sfc", 10), sized("b.sfc", 20), sized("notes.txt", 500)});
    const BatchPlan result = plan({one}, files);
    CHECK(result.start.size() == 1);
    if (result.start.size() != 1) return;
    const Item& item = result.start[0];
    CHECK(item.id == "7" && item.rom.id == 7 && item.rom.files.size() == 3);
    CHECK(item.state == State::Waiting && !item.replace && item.origin.empty() && item.reason.empty());
    CHECK(item.done == 0 && item.total == 30);
    CHECK(item.place.files.size() == 2 && item.place.refused.size() == 1);
    CHECK(result.bytes == 30 && result.freeBytes == files.space);
}

TEST(a_game_chosen_twice_appears_once) {
    MemoryFiles files;
    CHECK(names(plan({game(1), game(2), game(1)}, files).start) == (Names{"Game 1", "Game 2"}));
}

TEST(queued_and_unfinished_games_are_dropped) {
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Paused}) {
        MemoryFiles files;
        const BatchPlan result = plan({game(1), game(2)}, files, {queued(game(1), state)});
        CHECK(names(result.start) == Names{"Game 2"} && result.nameClash.empty());
    }
}

TEST(ready_and_failed_games_can_be_chosen_again) {
    for (const State state : {State::Ready, State::NeedsAttention}) {
        MemoryFiles files;
        CHECK(names(plan({game(1)}, files, {queued(game(1), state)}).start) == Names{"Game 1"});
        put(files, snes + "game1.sfc");
        CHECK(names(plan({game(1)}, files, {queued(game(1), state)}).existing) == Names{"Game 1"});
    }
}

TEST(existing_games_are_skipped_or_replaced) {
    MemoryFiles files;
    const Rom two = rom(2, {file("a.sfc"), file("b.sfc")});
    put(files, snes + "b.sfc");
    const std::vector<Rom> chosen = {two, game(3)};

    const BatchPlan skipped = plan(chosen, files);
    CHECK(names(skipped.existing) == Names{"Game 2"} && names(skipped.start) == Names{"Game 3"});

    const BatchPlan replaced = plan(chosen, files, {}, true);
    CHECK(replaced.existing.empty() && names(replaced.start) == (Names{"Game 2", "Game 3"}));
    CHECK(replaced.start.size() == 2 && replaced.start[0].replace && !replaced.start[1].replace);
}

TEST(a_folder_at_the_target_counts_as_existing) {
    MemoryFiles files;
    put(files, snes + "game1.sfc/inside");
    CHECK(names(plan({game(1)}, files).existing) == Names{"Game 1"});
}

TEST(a_failed_look_counts_as_existing) {
    MemoryFiles files;
    files.before = [&](std::string_view call, const std::string&) {
        if (call == "exists") files.failAt = files.calls + 1;
    };
    const BatchPlan result = rb::plan_batch({game(1)}, {}, files, {}, false);
    CHECK(result.start.empty() && names(result.existing) == Names{"Game 1"});
}

TEST(games_are_taken_in_order_while_they_fit) {
    MemoryFiles files;
    files.space = spare + 100;
    const BatchPlan result = plan({game(1, 60), game(2, 50), game(3, 40), game(4, 1)}, files);
    CHECK(names(result.start) == (Names{"Game 1", "Game 3"}));
    CHECK(names(result.noSpace) == (Names{"Game 2", "Game 4"}));
    CHECK(result.bytes == 100 && result.freeBytes == spare + 100);
}

TEST(queued_items_keep_their_space) {
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Paused}) {
        MemoryFiles files;
        files.space = spare + 100;
        const std::vector<Item> queue = {queued(game(8, 50), state, 20), queued(game(9, 40), state)};
        const BatchPlan result = plan({game(1, 31), game(2, 30)}, files, queue);
        CHECK(names(result.noSpace) == Names{"Game 1"} && names(result.start) == Names{"Game 2"});
    }
    for (const State state : {State::Ready, State::NeedsAttention}) {
        MemoryFiles files;
        files.space = spare + 100;
        CHECK(plan({game(1, 100)}, files, {queued(game(9, 40), state)}).start.size() == 1);
    }
}

TEST(a_failed_game_gets_the_space_of_its_own_part) {
    MemoryFiles files;
    files.space = spare + 100;
    const std::vector<Item> queue = {queued(game(1, 1000), State::NeedsAttention, 300)};
    CHECK(names(plan({game(1, 400)}, files, queue).start) == Names{"Game 1"});
    CHECK(names(plan({game(1, 401)}, files, queue).noSpace) == Names{"Game 1"});
    // Only when it starts, and only what it leaves.
    CHECK(names(plan({game(1, 401), game(2, 101)}, files, queue).noSpace) == (Names{"Game 1", "Game 2"}));
    CHECK(names(plan({game(2, 101)}, files, queue).noSpace) == Names{"Game 2"});
    CHECK(names(plan({game(1, 350), game(2, 51)}, files, queue).noSpace) == Names{"Game 2"});
    CHECK(plan({game(1, 350), game(2, 50)}, files, queue).start.size() == 2);
    // It may have to fill the reserve first.
    files.space = spare - 100;
    CHECK(plan({game(1, 200)}, files, queue).start.size() == 1);
    CHECK(plan({game(1, 201)}, files, queue).noSpace.size() == 1);
    // A finished game has no part.
    files.space = spare + 100;
    CHECK(plan({game(1, 101)}, files, {queued(game(1, 300), State::Ready, 300)}).noSpace.size() == 1);
}

TEST(space_never_wraps_around) {
    MemoryFiles files;
    files.space = spare - 1;
    CHECK(plan({game(1, 1)}, files).noSpace.size() == 1);

    files.space = spare + 100;
    Item odd = queued(game(9, 10), State::Waiting, 20);  // more done than there is
    CHECK(plan({game(1, 100)}, files, {odd}).start.size() == 1);
    CHECK(plan({game(1, 1)}, files, {queued(game(8, huge), State::Waiting), queued(game(9, huge), State::Waiting)})
              .noSpace.size() == 1);

    files.space = huge;
    CHECK(plan({rom(1, {sized("a.sfc", huge), sized("b.sfc", 2)})}, files).noSpace.size() == 1);
    CHECK(names(plan({game(1, huge - spare), game(2, huge - spare)}, files).start) == Names{"Game 1"});
}

TEST(a_replacement_needs_its_full_size) {
    MemoryFiles files;
    files.space = spare + 999;
    put(files, snes + "game1.sfc");
    const BatchPlan result = plan({game(1, 1000)}, files, {}, true);
    CHECK(result.start.empty() && names(result.noSpace) == Names{"Game 1"});
}

TEST(unreadable_free_space_leaves_the_check_to_the_queue) {
    MemoryFiles files;
    files.before = [&](std::string_view call, const std::string&) {
        if (call == "free_bytes") files.failAt = files.calls + 1;
    };
    const BatchPlan result =
        rb::plan_batch({game(1, huge), game(2, huge)}, {}, files, {queued(game(9), State::Waiting)}, false);
    CHECK(result.start.size() == 2 && result.noSpace.empty());
    CHECK(result.freeBytes == 0 && result.bytes == huge);
}

TEST(the_same_file_name_starts_once) {
    MemoryFiles files;
    const Rom a = rom(1, {file("same.sfc")}), b = rom(2, {file("other.sfc"), file("same.sfc")});
    const Rom c = rom(3, {file("other.sfc")});
    const BatchPlan result = plan({a, b, c}, files);
    // b isn't started, so it doesn't keep other.sfc from c.
    CHECK(names(result.start) == (Names{"Game 1", "Game 3"}) && result.nameClash == Names{"Game 2"});
}

TEST(a_game_that_doesnt_start_keeps_no_names) {
    MemoryFiles files;
    files.space = spare + 100;
    const Rom big = rom(1, {sized("same.sfc", 200)}), small = rom(2, {sized("same.sfc", 100)});
    const BatchPlan result = plan({big, small}, files);
    CHECK(names(result.noSpace) == Names{"Game 1"} && names(result.start) == Names{"Game 2"});
}

TEST(a_queued_file_name_is_taken) {
    const Rom mine = rom(1, {file("same.sfc")}), theirs = rom(2, {file("same.sfc")});
    for (const State state :
         {State::Waiting, State::Downloading, State::Checking, State::Paused, State::NeedsAttention}) {
        MemoryFiles files;
        CHECK(plan({mine}, files, {queued(theirs, state)}).nameClash == Names{"Game 1"});
    }
    MemoryFiles files;
    CHECK(plan({mine}, files, {queued(theirs, State::Ready)}).start.size() == 1);
    // Its own failed item is replaced, but another one with the name still counts.
    CHECK(plan({mine}, files, {queued(mine, State::NeedsAttention)}).start.size() == 1);
    CHECK(plan({mine}, files, {queued(mine, State::NeedsAttention), queued(theirs, State::Waiting)}).nameClash.size() ==
          1);
    CHECK(plan({mine}, files, {queued(theirs, State::Waiting), queued(mine, State::NeedsAttention)}).nameClash.size() ==
          1);
}

TEST(a_game_with_some_refused_files_starts_with_the_rest) {
    MemoryFiles files;
    const BatchPlan result = plan({rom(1, {file("a.sfc"), file("b.txt")})}, files);
    CHECK(result.start.size() == 1 && result.start[0].place.files.size() == 1 && result.unsupported.empty());
}

TEST(disc_sets_are_all_or_nothing) {
    CHECK(refusal(rom(1, {file("G.cue"), file("G.bin"), file("t.wav")}, "psx")) ==
          "This app can't save all of this disc's tracks");
}

TEST(the_reason_shown_is_the_one_about_the_game) {
    RomFile gone = file("a.sfc");
    gone.missing = true;
    const std::string badType = "This file type can't be downloaded";
    const std::string extra = "Only the game itself can be downloaded, not extras";

    CHECK(refusal(rom(1, {file("a.zip")}, "n64")) == "Not supported on this PS3 yet");
    CHECK(refusal(rom(1, {}, "ps2")) == "PS2 discs don't start on PS3s with HEN");
    CHECK(refusal(rom(1, {})) == "This game has no files");
    CHECK(refusal(rom(1, {file("readme.txt"), gone})) == "Missing on the server");
    CHECK(refusal(rom(1, {file("hack.sfc", "", "hack"), file("a.rar")})) == badType);
    CHECK(refusal(rom(1, {file("hack.sfc", "", "hack")})) == extra);
    CHECK(refusal(rom(1, {file("a.rar", "", "hack"), file("b.sfc", "", "hack")})) == badType);
    CHECK(refusal(rom(1, {file("a.rar"), file("b.chd")}, "psx")) ==
          "The PS3 can't play CHD files. This game needs to be .bin and .cue.");
}

TEST(thousands_of_games) {
    MemoryFiles files;
    std::vector<Rom> chosen;
    std::vector<Item> queue;
    for (int i = 0; i < 4000; ++i) chosen.push_back(game(i));
    for (int i = 0; i < 4000; i += 2) queue.push_back(queued(game(i), State::Waiting));
    CHECK(plan(chosen, files, queue).start.size() == 2000);
}

// ---- Zips that are unpacked

TEST(a_zipped_game_is_there_when_its_game_is) {
    const Rom one = rom(1, {file("G.zip")}, "gbc");
    const std::string games = "/dev_hdd0/ps3gba/roms/", zip = "/dev_hdd0/ROMS/gbc/G.zip";
    for (const char* name : {"G.gbc", "G.gb"}) {
        MemoryFiles files;
        put(files, games + name);
        CHECK(plan({one}, files).existing.size() == 1);
        const BatchPlan replaced = plan({one}, files, {}, true);
        CHECK(replaced.start.size() == 1 && replaced.start.at(0).replace);
    }
    MemoryFiles files;
    put(files, games + "G.gba");
    put(files, games + "G.zip");
    put(files, zip);
    CHECK(plan({one}, files).start.size() == 1 && !plan({one}, files).start.at(0).replace);
    // A zip that is to stay needs its own name too.
    CHECK(rb::plan_batch({one}, {}, files, {}, false, "", true).existing.size() == 1);
    CHECK(rb::plan_batch({one}, {}, files, {}, true, "", true).start.at(0).replace);
}

TEST(a_zipped_game_is_there_with_any_case_of_its_ending) {
    const std::string games = "/dev_hdd0/ps3gba/roms/";
    for (const char* name : {"G.GBC", "G.Gb"}) {
        MemoryFiles files;
        put(files, games + name);
        CHECK(plan({rom(1, {file("G.zip")}, "gbc")}, files).existing.size() == 1);
        CHECK(plan({rom(1, {file("g.zip")}, "gbc")}, files).existing.empty());  // the rest of the name counts as it is
    }
    // One look at the folder for all games. When that fails, each is looked for.
    std::vector<Rom> many;
    for (int i = 0; i < 50; ++i) many.push_back(rom(i + 1, {file("G" + std::to_string(i) + ".zip")}, "gb"));
    MemoryFiles files;
    put(files, games + "G7.GB");
    put(files, games + "G8.gb");
    int calls = files.calls;
    CHECK(plan(many, files).existing.size() == 2 && files.calls - calls <= 3);
    files.before = [&](std::string_view call, const std::string&) {
        if (call == "list") files.failAt = files.calls + 1;
    };
    CHECK(rb::plan_batch(many, {}, files, {}, false).existing.size() == 1);
}

TEST(zipped_games_of_two_consoles_with_one_name) {
    MemoryFiles files;
    const Rom gb = rom(1, {file("G.zip")}, "gb"), gbc = rom(2, {file("G.zip")}, "gbc"), gba = rom(3, {file("G.gba")}, "gba"),
              plain = rom(4, {file("G (2).gb")}, "gb"), snes = rom(5, {file("G.zip")});
    CHECK(names(plan({gb, gbc, gba, plain, snes}, files).start) == (Names{"Game 1", "Game 4", "Game 5"}));
    CHECK(plan({gb, gbc, gba}, files).nameClash == (Names{"Game 2", "Game 3"}));
    CHECK(plan({gbc, gba, plain}, files, {queued(gb, State::Waiting)}).nameClash == (Names{"Game 2", "Game 3"}));
    CHECK(plan({gb}, files, {queued(gba, State::NeedsAttention)}).nameClash == Names{"Game 1"});
    CHECK(plan({gb}, files, {queued(gb, State::NeedsAttention)}).start.size() == 1);
    CHECK(plan({gb}, files, {queued(gba, State::Ready)}).start.size() == 1);
}

// ---- Licences

namespace {
const std::string licencePath = "/dev_hdd0/exdata/" + contentId + ".rap", packagePath = "/dev_hdd0/packages/a.pkg";
Rom store_game(int id = 1) { return rom(id, {file("a.pkg"), rap(contentId + ".rap")}, "ps3"); }
Rom licence_of(Rom game) {
    for (RomFile& one : game.files) one.leftOut = !one.name.ends_with(".rap");
    return game;
}
Item queued_licence(const Rom& of, State state) {
    Item item = queued(licence_of(of), state);
    item.id = rb::item_id(of.id, true);
    return item;
}
BatchPlan look(const Rom& one, MemoryFiles& files, const std::vector<Item>& queue = {}, bool replace = false) {
    return rb::plan_batch({one}, {}, files, queue, replace);
}
}  // namespace

TEST(a_licence_that_is_there_is_left_out) {
    MemoryFiles files;
    const BatchPlan fresh = plan({store_game()}, files);
    CHECK(fresh.start.size() == 1 && fresh.start[0].place.files.size() == 2 && fresh.bytes == 1016);
    put(files, licencePath);
    for (const bool replace : {false, true}) {
        const BatchPlan result = plan({store_game()}, files, {}, replace);
        CHECK(result.existing.empty() && result.start.size() == 1 && result.bytes == 1000);
        CHECK(result.start.size() == 1 && !result.start[0].replace && result.start[0].place.files.size() == 1);
    }
    put(files, packagePath);
    CHECK(plan({store_game()}, files).existing.size() == 1);
    const BatchPlan replaced = plan({store_game()}, files, {}, true);
    CHECK(replaced.start.size() == 1 && replaced.start[0].replace && replaced.start[0].total == 1000);
}

TEST(a_licence_that_cannot_be_looked_at_is_left_to_the_queue) {
    MemoryFiles files;
    files.before = [&](std::string_view call, const std::string& path) {
        if (call == "size" && path == licencePath) files.failAt = files.calls + 1;
    };
    CHECK(look(store_game(), files).start.at(0).place.files.size() == 2);
}

TEST(only_the_licence) {
    MemoryFiles files;
    put(files, packagePath);
    const Rom only = licence_of(store_game());
    const BatchPlan result = plan({only}, files, {queued(store_game(), State::Ready)});
    CHECK(result.existing.empty() && result.start.size() == 1 && result.bytes == 16);
    CHECK(result.start.size() == 1 && result.start[0].id == "1-licence" && result.start[0].rom.id == 1);
    CHECK(result.start.size() == 1 && !result.start[0].replace && rb::is_licence_only(result.start[0]));
    CHECK(rb::game_id(result.start.at(0)) == "1" && rb::game_id(queued(store_game(), State::Ready)) == "1");

    put(files, licencePath);
    CHECK(refusal(only).empty());
    const BatchPlan there = plan({only}, files);
    CHECK(there.start.empty() && there.unsupported.at(0).second == "Its licence is already on this PS3");
}

TEST(a_game_and_its_licence_in_the_queue) {
    MemoryFiles files;
    const Rom whole = store_game(), only = licence_of(whole);
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Paused}) {
        CHECK(look(whole, files, {queued(whole, state)}).queued == Names{"Game 1"});
        CHECK(look(whole, files, {queued_licence(whole, state)}).queued == Names{"Game 1"});
        CHECK(look(only, files, {queued(whole, state)}).queued == Names{"Game 1"});
        CHECK(look(only, files, {queued_licence(whole, state)}).queued == Names{"Game 1"});
    }
    CHECK(look(whole, files, {queued(whole, State::NeedsAttention)}).start.size() == 1);
    CHECK(look(whole, files, {queued_licence(whole, State::NeedsAttention)}).start.size() == 1);
    CHECK(look(only, files, {queued_licence(whole, State::NeedsAttention)}).start.size() == 1);
    // The failed game has the licence too, and what it has downloaded stays.
    CHECK(look(only, files, {queued(whole, State::NeedsAttention)}).queued == Names{"Game 1"});
    // Another game with the same licence.
    CHECK(look(store_game(2), files, {queued_licence(whole, State::Waiting)}).nameClash == Names{"Game 2"});
}

TEST(a_licence_and_the_same_id_on_another_server) {
    MemoryFiles files;
    const Rom whole = store_game(), only = licence_of(whole);
    const auto ask = [&](const Rom& one, Item item, const std::string& from) {
        item.origin = from;
        return rb::plan_batch({one}, {}, files, {item}, false, "https://here:443");
    };
    const Rom other = rom(1, {file("b.pkg"), rap(otherId + ".rap")}, "ps3");  // what has the id 1 there
    for (const State state : {State::Waiting, State::Paused, State::NeedsAttention}) {
        const bool failed = state == State::NeedsAttention;
        CHECK(ask(only, queued(other, state), "https://there:443").start.size() == 1);
        CHECK(ask(only, queued(other, state), "https://here:443").queued.size() == 1);
        // It would need the same .part file.
        CHECK(ask(only, queued(whole, state), "https://there:443").nameClash.size() == 1);
        // Two licences have one id in the queue, so only a failed one is replaced.
        CHECK(ask(only, queued_licence(whole, state), "https://there:443").start.size() == (failed ? 1 : 0));
        CHECK(ask(whole, queued_licence(other, state), "https://there:443").start.size() == 1);
        // A failed licence with the same file is replaced too, whatever its server and its game's id.
        CHECK(ask(whole, queued_licence(whole, state), "https://there:443").start.size() == (failed ? 1 : 0));
        CHECK(ask(whole, queued_licence(whole, state), "https://there:443").nameClash.size() == (failed ? 0 : 1));
        CHECK(ask(store_game(2), queued_licence(whole, state), "https://there:443").start.size() == (failed ? 1 : 0));
        CHECK(ask(licence_of(store_game(2)), queued_licence(whole, state), "https://there:443").nameClash.size() == 1);
        CHECK(ask(whole, queued_licence(whole, state), "https://here:443").start.size() == (failed ? 1 : 0));
        // Whole games are told apart by their id alone.
        CHECK(ask(whole, queued(other, state), "https://there:443").start.size() == (failed ? 1 : 0));
    }
}

TEST(why_a_game_with_a_licence_cannot_be_downloaded) {
    RomFile gone = file("a.pkg");
    gone.missing = true;
    CHECK(refusal(rom(1, {rap(contentId + ".rap"), gone}, "ps3")) == "Missing on the server");
    CHECK(refusal(rom(1, {rap(contentId + ".rap")}, "ps3")) == "This game has a licence file but no package");
}

TEST(a_game_that_has_another_name) {
    MemoryFiles files;
    std::string disc(0x9000, '\0');
    files.files["/dev_hdd0/PS3ISO/other.iso"] = {disc.replace(0x810, 10, "BLUS-00001"), 0x9000, true};
    Rom stone = rom(1, {sized("stone.iso", 1000)}, "ps3");
    stone.titleId = "BLUS00001";
    rb::SameIds ids(files);
    const BatchPlan keep = rb::plan_batch({stone}, {}, files, {}, false, {}, false, nullptr, false, &ids);
    CHECK(keep.start.empty() && names(keep.existing) == Names{"Game 1"} && keep.otherNames.at(1).name == "other.iso");
    const BatchPlan again = rb::plan_batch({stone}, {}, files, {}, true, {}, false, nullptr, false, &ids);
    CHECK(again.start.size() == 1 && !again.start[0].replace && again.existing.empty());
    // Its own name says it first.
    put(files, "/dev_hdd0/PS3ISO/stone.iso");
    const BatchPlan own = rb::plan_batch({stone}, {}, files, {}, true, {}, false, nullptr, false, &ids);
    CHECK(own.start.size() == 1 && own.start[0].replace && own.otherNames.empty());
}

TEST_MAIN
