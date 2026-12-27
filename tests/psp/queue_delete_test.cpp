// Deleting games because the player says so. After each test every other file on the stick has to be as it was.
#include "queue_stick.hpp"

#include <thread>

using rb::DeletedGame;
using rb::GameToDelete;
using rb::Stays;

namespace {

const std::string a = iso + "a.iso", b = iso + "Cat/b.iso", c = iso + "c.iso", e = eboots + "SLUS00001", rom = retro + "a.sfc";
const std::string awayText = "The memory stick isn't there";

// What may never go, whatever the names say.
const Strings others = {
    "ms0:/PSP/SAVEDATA/ULUS00001DATA00/DATA.BIN", "ms0:/PSP/SAVEDATA/ULUS00001DATA00/PARAM.SFO", "ms0:/PSP/SAVEDATA/SLUS00001/SCEVMC0.VMP",
    "ms0:/PSP/PPSSPP_STATE/ULUS00001_1.ppst", "ms0:/PSP/GAME/ULUS00001/PBOOT.PBP", retro + "a.srm", retro + "a.sav", retro + "a.state",
    retro + "a.state1", retro + "a.state.auto", retro + "a.sfc.srm", retro + "a.png", retro + "a.cht", retro + "a.txt", retro + "a 2.sfc", retro + "aa.sfc",
    retro + "states/a.state", retro + "saves/a.srm", "ms0:/ROMs/gba/a.gba", iso + "a.txt", iso + "a (2).iso", iso + "Cat/a.cso", data + "/a.sfc"};

struct Games : Stick {
    explicit Games(uint64_t free = 10'000'000) : Stick(free) {
        for (const std::string& path : others) world.put(path, "kept: " + path);
        world->http.chunk = 1000;
    }
    static GameToDelete one(int id, std::vector<Deletion> parts) { return {id, server, std::move(parts)}; }
    // The game that was put there last.
    Deletion last() {
        const Deletion part = ticked.back();
        ticked.clear();
        return part;
    }
    GameToDelete a_disc(int id, const std::string& path, size_t size = 50000) {
        disc(path, size, "ULUS-0000" + std::to_string(id));
        return one(id, {last()});
    }
    GameToDelete an_eboot(int id) {
        eboot(e, 60000, "SLUS00001");
        return one(id, {last()});
    }
    GameToDelete a_rom(int id, const std::string& path = rom, const std::string& content = "a rom") {
        world.put(path, content);
        return one(id, {{OnStick::Retro, path, content.size()}});
    }
    // One after the other, as the app does with what the queue says.
    std::vector<DeletedGame> results(int runs = 1) {
        for (int i = 0; i < runs; ++i) {
            world->run();
            ++world.clock;
        }
        return world->queue.take_deleted();
    }
    std::vector<DeletedGame> erase(std::vector<GameToDelete> games) {
        world->queue.delete_games(std::move(games));
        return results();
    }
    Stays why(GameToDelete game) {
        const std::vector<DeletedGame> found = erase({std::move(game)});
        CHECK(found.size() == 1);
        return found.empty() ? Stays::No : found[0].stays;
    }
};

}  // namespace

TEST(each_kind_of_game_goes_and_nothing_else) {
    Games stick;
    std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.a_disc(2, b), stick.an_eboot(3), stick.a_rom(4), stick.a_rom(5, retro + "b.zip")};
    const Drive before = stick.drive();
    const std::vector<DeletedGame> done = stick.erase(games);
    const Strings gone = {a, b, e, rom, retro + "b.zip"};
    CHECK(done.size() == 5 && stick.drive() == stick.after(before, gone, {}));
    for (size_t i = 0; i < done.size(); ++i)
        CHECK(done[i].rom == static_cast<int>(i) + 1 && done[i].origin == server && done[i].stays == Stays::No && done[i].gone == Strings{gone[i]});
    // The EBOOT goes first, and the folder last.
    CHECK(stick.removed == (Strings{a, b, e + "/EBOOT.PBP", e + "/KEYS.BIN", e + "/DOCUMENT.DAT", e, rom, retro + "b.zip"}));
    CHECK(stick->queue.take_deleted().empty() && stick.saved().empty());
    CHECK(stick.results(5).empty());
}

TEST(nothing_goes_by_a_name_that_no_game_has) {
    Games stick;
    const Drive before = stick.drive();
    std::vector<GameToDelete> games;
    for (const std::string& path : others)
        for (const OnStick kind : {OnStick::Retro, OnStick::Disc, OnStick::Eboot})
            // Some of these are games, but for the size.
            games.push_back(stick.one(1, {{kind, path, before.contains(path) && !rb::may_be_deleted(kind, path) ? before.at(path).size() : 3}}));
    for (const char* path : {"ms0:/a.sfc", "ms0:/PSP/SAVEDATA/a.sfc", "ms0:/PSP/SYSTEM/a.bin", "ms0:/ROMs/../PSP/a.sfc", "ms0:/ROMs//a.sfc", "host0:/ROMs/a.sfc",
                             "ms0:/PSP/GAME/SAVEBRIDGE/a.zip", "ms0:/PSP/GAME/ROMMBRIDGE/a.zip", "ms0:/ROMs/snes/.sfc", "ms0:/ROMs/snes/saves/a.bin", "",
                             "ms0:/ROMs/snes/a.iso", "ms0:/ROMs/snes/a.pbp", "ms0:/seplugins/a.bin"}) {
        if (path[0] != 0) stick.world.put(path, "abc");
        games.push_back(stick.one(1, {{OnStick::Retro, path, 3}}));
    }
    const Drive with = stick.drive();
    const size_t count = games.size();
    const std::vector<DeletedGame> done = stick.erase(std::move(games));
    CHECK(done.size() == count && std::ranges::all_of(done, [](const DeletedGame& one) { return one.stays == Stays::Changed && one.gone.empty(); }));
    CHECK(stick.removed.empty() && stick.drive() == with);
}

TEST(what_changed_since_the_question_stays) {
    const auto stays = [](const auto& make, const auto& change) {
        Games stick;
        const GameToDelete game = make(stick);
        change(stick);
        const Drive before = stick.drive();
        CHECK(stick.why(game) == Stays::Changed && stick.removed.empty() && stick.drive() == before);
    };
    const auto disc = [](Games& stick) { return stick.a_disc(1, a); };
    stays(disc, [](Games& stick) { stick.world.put(a, an_iso("ULUS-00001", 50001)); });
    stays(disc, [](Games& stick) { stick.world.put(a, an_iso("ULUS-00002", 50000)); });
    stays(disc, [](Games& stick) { stick.world.files.files.erase(a); });
    const auto eboot = [](Games& stick) { return stick.an_eboot(1); };
    for (const char* name : {"/PBOOT.PBP", "/SAVE.DAT", "/data/a.bin"}) stays(eboot, [&](Games& stick) { stick.world.put(e + name, "of something else"); });
    stays(eboot, [](Games& stick) { stick.world.put(e + "/KEYS.BIN", "other keys"); });
    stays(eboot, [](Games& stick) { stick.world.files.files.erase(e + "/EBOOT.PBP"); });
    const auto rom = [](Games& stick) { return stick.a_rom(1); };
    stays(rom, [](Games& stick) { stick.world.put(::rom, "another rom"); });
    stays(rom, [](Games& stick) { stick.world.files.files.erase(::rom); });
    stays(rom, [](Games& stick) {
        stick.world.files.files.erase(::rom);
        stick.world.put(::rom + "/a.sfc", "a rom");
    });
}

TEST(of_a_set_of_discs_all_go_or_none) {
    for (const bool changed : {false, true}) {
        Games stick;
        GameToDelete game = stick.a_disc(1, a), second = stick.a_disc(2, b);
        game.parts.push_back(second.parts[0]);
        if (changed) stick.world.put(b, an_iso("ULUS-00002", 60000));
        const Drive before = stick.drive();
        CHECK(stick.why(game) == (changed ? Stays::Changed : Stays::No));
        CHECK(stick.drive() == stick.after(before, changed ? Strings{} : Strings{a, b}, {}));
    }
}

TEST(a_game_of_a_download_stays) {
    for (const bool failed : {false, true}) {
        Games stick;
        const GameToDelete replaced = stick.a_disc(1, a), copy = stick.a_disc(7, c), away = stick.a_disc(9, b), retroGame = stick.a_rom(2);
        const Item psp = stick.psp(1, "new name [ULUS-00007].iso", an_iso("ULUS-00001", 50000), true), snes = stick.game(8, 5000);
        Item same = snes;
        same.place.files[0].second.name = "A.SFC";
        stick->queue.add({psp, same});
        if (failed) {
            stick.world.http.served.clear();
            stick->run();
            CHECK(stick->state("1") == State::NeedsAttention && stick->state("8") == State::NeedsAttention);
        } else {
            stick->queue.pause_all();
        }
        const Drive before = stick.drive();
        for (const GameToDelete& game : {replaced, copy, retroGame}) CHECK(stick.why(game) == Stays::Download);
        CHECK(stick.removed.empty() && stick.drive() == before);
        // The same number on another server is another game.
        GameToDelete other = away;
        other.rom = 1;
        CHECK(stick.why(other) == Stays::Download);
        other.origin = "https://other.example.com";
        CHECK(stick.why(other) == Stays::No && stick.removed == Strings{b});
    }
}

TEST(a_game_that_is_ticked_to_make_room_stays) {
    Games stick(10000);
    const GameToDelete game = stick.a_disc(1, a);
    stick->queue.add({stick.game(5, 45000)}, game.parts);
    stick->queue.pause_all();
    const Drive before = stick.drive();
    CHECK(stick.why(game) == Stays::Ticked && stick.drive() == before && stick.saved().size() == 1);
    // Then it goes for the download, as before.
    stick->queue.resume_all();
    stick->run();
    CHECK(stick->all_ready() && stick.removed == Strings{a});
}

TEST(one_that_fails_does_not_stop_the_others) {
    Games stick;
    const std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.a_disc(2, b), stick.a_disc(3, c)};
    const Drive before = stick.drive();
    stick.fail_once("remove", b);
    const std::vector<DeletedGame> done = stick.erase(games);
    CHECK(done.size() == 3 && done[0].stays == Stays::No && done[1].stays == Stays::Failed && done[2].stays == Stays::No);
    CHECK(stick.drive() == stick.after(before, {a, c}, {}) && done[1].gone.empty());
    // It isn't tried again without the player.
    CHECK(stick.results(5).empty() && stick.drive() == stick.after(before, {a, c}, {}) && stick.saved().empty());
}

TEST(the_rest_of_an_eboot_goes_a_little_later) {
    Games stick;
    const GameToDelete game = stick.an_eboot(1);
    const Drive before = stick.drive();
    stick.fail_once("remove", e + "/KEYS.BIN");
    const std::vector<DeletedGame> done = stick.erase({game});
    CHECK(done.size() == 1 && done[0].stays == Stays::Failed && done[0].gone == Strings{e} && !stick.world.has(e + "/EBOOT.PBP"));
    CHECK(stick.results(5).empty() && stick.drive() == stick.after(before, {e}, {}) && stick.saved().empty());
}

TEST(it_goes_while_a_download_goes_on) {
    Games stick;
    const GameToDelete first = stick.a_disc(1, a), second = stick.a_rom(2);
    const Drive before = stick.drive();
    const Item game = stick.game(5, 20000);
    int there = 0;
    stick.world.http.onChunk = [&](size_t sent) {
        ++stick.world.clock;
        if (sent == 3000) stick->queue.delete_games({first, second});
        if (sent == 8000) there = static_cast<int>(stick->queue.take_deleted().size()) + 10 * stick.world.has(a) + 10 * stick.world.has(rom);
    };
    stick->queue.add({game});
    stick->run();
    CHECK(there == 2 && stick->all_ready() && stick.world.http.fetches.size() == 1 && stick.drive() == stick.after(before, {a, rom}, {game}));
}

TEST(paused_or_signed_out_it_goes_too) {
    for (const bool signedOut : {false, true}) {
        Games stick;
        const GameToDelete game = stick.a_disc(1, a);
        stick->queue.add({stick.game(5, 20000)});
        if (signedOut) stick->account = {};
        else stick->queue.pause_all();
        stick.results(3);
        CHECK(stick.why(game) == Stays::No && !stick.world.has(a) && stick.world.http.fetches.empty());
    }
}

TEST(the_download_of_another_game_with_the_same_file_leaves_the_list) {
    Games stick;
    const Item done = stick.psp(1, "a.iso", an_iso("ULUS-00001", 50000), false), other = stick.game(2, 1000);
    stick->queue.add({done, other});
    stick->run();
    stick.tick(a);
    const rb::Deletion file = stick.last();
    // When it stays, so does the download.
    const MemoryFiles::File whole = stick.world.files.files.at(a);
    stick.world.put(a, "changed");
    CHECK(stick.why(stick.one(7, {file})) == Stays::Changed && stick->queue.items().size() == 2);
    stick.world.files.files.at(a) = whole;
    CHECK(stick.why(stick.one(7, {file})) == Stays::No && !stick.world.has(a));
    CHECK(stick->queue.items().size() == 1 && stick->state("2") == State::Ready);
}

TEST(its_finished_download_leaves_the_list) {
    Games stick;
    const Item done = stick.psp(1, "a.iso", an_iso("ULUS-00001", 50000), false), other = stick.game(2, 1000);
    stick->queue.add({done, other});
    stick->run();
    CHECK(stick->all_ready());
    const std::vector<rb::PlacedFile> placed = stick->queue.placed();
    CHECK(placed == (std::vector<rb::PlacedFile>{{1, server, a, 50000}, {2, server, retro + "game2.sfc", 1000}}) ||
          placed == (std::vector<rb::PlacedFile>{{2, server, retro + "game2.sfc", 1000}, {1, server, a, 50000}}));
    stick.tick(a);
    CHECK(stick.why(stick.one(1, {stick.last()})) == Stays::No);
    CHECK(stick->queue.items().size() == 1 && stick->state("2") == State::Ready && !stick.world.has(a) && stick.world.complete(other));
    stick.world.start();
    CHECK(stick->queue.items().size() == 1);
    // One that stays keeps its download.
    stick.world.put(retro + "game2.sfc", "changed");
    CHECK(stick.why(stick.one(2, {{OnStick::Retro, retro + "game2.sfc", 1000}})) == Stays::Changed && stick->queue.items().size() == 1);
}

TEST(when_the_queue_cannot_be_saved_nothing_goes) {
    Games stick;
    const std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.a_disc(2, b)};
    const Drive before = stick.drive();
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        stick.note(call, path);
        if (call == "write_atomic" && path == queueFile) stick.world.files.failAt = stick.world.files.calls + 1;
    };
    const std::vector<DeletedGame> done = stick.erase(games);
    CHECK(done.size() == 2 && std::ranges::all_of(done, [](const DeletedGame& one) { return one.stays == Stays::Failed; }));
    stick.watch();
    CHECK(stick.results(40).empty() && stick.removed.empty() && stick.drive() == before);
}

TEST(the_stick_or_the_other_drive_is_out) {
    Games stick;
    const GameToDelete here = stick.a_disc(1, a), other = stick.a_disc(2, "ef0:/ISO/b.iso");
    const Drive before = stick.drive();
    stick.world.files.noDrives = {"ef0:"};
    const std::vector<DeletedGame> done = stick.erase({other, here});
    CHECK(done.size() == 2 && done[0].stays == Stays::Unread && done[1].stays == Stays::No && stick.drive() == stick.after(before, {a}, {}));
    // Another stick, with a game that looks the same.
    Games changed;
    const GameToDelete game = changed.a_disc(1, a);
    changed->run();
    changed.world.put(data + "/install-id.txt", std::string(32, 'b'));
    CHECK(changed.why(game) == Stays::Unread && changed.removed.empty() && changed.world.has(a));
    changed.world.put(data + "/install-id.txt", std::string(32, 'a'));
    CHECK(changed.results(5).empty() && changed.world.has(a));
}

// The app goes on running, as when the PSP slept: at one call everything fails, and a moment later it works again. What the queue
// says is true then, and it doesn't come back to a game that stayed.
TEST(the_stick_is_out_at_every_call_of_a_deletion) {
    int calls = 0;
    for (const bool forLong : {false, true})
        for (int at = 0; at <= calls && !check::failed; ++at) {
            Games stick;
            const std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.an_eboot(2), stick.a_rom(3)};
            const Strings paths = {a, e, rom};
            const Drive before = stick.drive();
            stick.world.files.calls = 0;
            (forLong ? stick.world.files.losePowerAt : stick.world.files.failAt) = at;
            stick->queue.delete_games(games);
            std::vector<DeletedGame> done = stick.results(2);
            if (at == 0) calls = stick.world.files.calls;
            stick.world.files.restart();
            for (const DeletedGame& one : stick.results(40)) done.push_back(one);
            CHECK(done.size() == 3);
            Strings gone;
            for (size_t i = 0; i < done.size(); ++i) {
                const bool there = stick.world.has(paths[i] + (i == 1 ? "/EBOOT.PBP" : ""));
                if (!there) gone.push_back(paths[i]);
                CHECK(!there || done[i].stays != Stays::No);
                CHECK(there == done[i].gone.empty());
            }
            CHECK(stick.drive() == stick.after(before, gone, {}) && stick.saved().empty());
            if (check::failed) std::printf("  %s at call %d\n", forLong ? "out" : "failed", at);
        }
    CHECK(calls > 30);
}

TEST(a_power_cut_at_every_call_of_a_deletion) {
    int calls = 0;
    for (const bool lastCallDone : {false, true})
        for (int at = 0; at <= calls && !check::failed; ++at) {
            Games stick;
            const std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.an_eboot(2), stick.a_rom(3)};
            const Drive before = stick.drive();
            stick.world.files.calls = 0;
            stick.world.files.losePowerAt = at;
            stick.world.files.lastCallDone = lastCallDone;
            stick.erase(games);
            if (at == 0) calls = stick.world.files.calls;
            stick.world.files.restart();
            // Without a new word from the player the rest of a game goes, and no whole one.
            const Strings paths = {a, e + "/EBOOT.PBP", rom};
            Strings gone;
            for (const std::string& path : paths)
                if (!stick.world.has(path)) gone.push_back(path == paths[1] ? e : path);
            stick.world.start();
            for (int i = 0; i < 5; ++i) {
                ++stick.world.clock;
                stick->run();
            }
            CHECK(stick.drive() == stick.after(before, gone, {}) && stick.saved().empty() && stick->queue.take_deleted().empty());
            if (at == 0) CHECK(gone.size() == 3);
            if (check::failed) std::printf("  power cut at call %d\n", at);
        }
    CHECK(calls > 30);
}

TEST(stopped_in_between_the_rest_goes_with_the_next_run) {
    Games stick;
    const std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.a_disc(2, b)};
    const Drive before = stick.drive();
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        stick.note(call, path);
        if (call == "remove" && path == a) stick->stop = true;
    };
    CHECK(stick.erase(games).size() == 1 && stick.drive() == stick.after(before, {a}, {}));
    stick->stop = false;
    const std::vector<DeletedGame> done = stick.results();
    CHECK(done.size() == 1 && done[0].rom == 2 && done[0].stays == Stays::No && stick.drive() == stick.after(before, {a, b}, {}));
}

// At each call to the stick in turn.
TEST(short_memory_anywhere_while_games_go) {
    int at = 0;
    for (bool thrown = true; thrown && !check::failed; ++at) {
        Games stick;
        const std::vector<GameToDelete> games = {stick.a_disc(1, a), stick.an_eboot(2), stick.a_rom(3)};
        const Drive before = stick.drive();
        stick->queue.delete_games(games);
        int calls = 0;
        thrown = false;
        stick.world.files.before = [&](std::string_view call, const std::string&) {
            if (calls++ != at || call == "drop") return;
            thrown = true;
            throw std::bad_alloc();
        };
        stick->run();
        thrown = thrown || calls > at;  // a drop that was left out
        const std::vector<DeletedGame> done = stick.results(5);
        // What was begun is finished in any case. The others go too, or the player is told.
        Strings gone;
        for (size_t i = 0; i < games.size(); ++i)
            if (!stick.world.has(i == 1 ? e + "/EBOOT.PBP" : games[i].parts[0].path)) gone.push_back(games[i].parts[0].path);
        CHECK(done.size() == 3 && stick.drive() == stick.after(before, gone, {}) && stick.saved().empty());
        for (size_t i = 0; i < done.size(); ++i) CHECK(done[i].stays != Stays::No || std::ranges::contains(gone, games[i].parts[0].path));
        if (check::failed) std::printf("  call %d\n", at);
    }
    CHECK(at > 30);
}

// The player adds and deletes while it works.
TEST(the_player_goes_on_while_games_go) {
    Games stick;
    std::vector<GameToDelete> games;
    Strings gone;
    for (int i = 0; i < 8; ++i) {
        gone.push_back(iso + "game " + std::to_string(i) + ".iso");
        games.push_back(stick.a_disc(i, gone.back(), 40000));
    }
    std::vector<Item> items;
    for (int id = 11; id <= 18; ++id) items.push_back(stick.game(id, 3000));
    const Drive before = stick.drive();
    std::atomic<bool> done = false;
    size_t told = 0;
    std::thread player([&] {
        for (size_t i = 0; i < items.size(); ++i) {
            stick->queue.add({items[i]});
            stick->queue.delete_games({games[i]});
            (void)stick->queue.placed();
            told += stick->queue.take_deleted().size();
        }
        done = true;
    });
    while (!done) stick->run();
    player.join();
    told += stick.results(3).size();
    CHECK(told == games.size() && stick->all_ready() && stick.drive() == stick.after(before, gone, items));
}

// While a download is about to make room with a ticked game, the player deletes another one, and that frees enough.
TEST(what_the_player_deletes_can_save_a_ticked_game) {
    for (const bool before : {true, false}) {  // the look at the ticked game
        for (const bool enough : {true, false}) {
            Games stick(10000);
            const GameToDelete mine = stick.a_disc(3, c, enough ? 80000 : 40000);
            stick.disc(a, 50000, "ULUS-00001");
            const std::vector<Deletion> ticked = {stick.last()};
            const Item game = stick.game(5, enough ? 45000 : 58000);
            bool asked = false;
            stick.world.files.before = [&](std::string_view call, const std::string& path) {
                stick.note(call, path);
                if (asked || stick.world.http.fetches.empty() || (before ? call != "free_bytes" : path != a)) return;
                asked = true;
                stick->queue.delete_games({mine});
                ++stick.world.clock;
            };
            stick->queue.add({game}, ticked);
            stick->run();
            CHECK(asked && stick->all_ready() && !stick.world.has(c) && stick.world.has(a) == enough);
            CHECK(stick.removed == (enough ? Strings{c} : Strings{c, a}));
        }
    }
}

TEST_MAIN
