// Deleting the games that the player ticked, when a download needs their space. After most tests every other file on the
// stick has to be as it was.
#include "../../core/source/making_room.hpp"
#include "../../core/source/queue_file.hpp"
#include "games.hpp"
#include "queue_tools.hpp"
#include "rb/room.hpp"
#include "short_memory.hpp"
#include "zips.hpp"

#include <thread>
#include <utility>

using rb::Deletion;
using rb::OnStick;

namespace {

using Strings = std::vector<std::string>;
using Drive = std::map<std::string, std::string>;

const std::string iso = "ms0:/ISO/", eboots = "ms0:/PSP/GAME/", retro = "ms0:/ROMs/snes/";
const std::string noSpace = "Not enough space";

struct Stick {
    World world;
    std::vector<Deletion> ticked;
    Strings removed;  // every file and folder that the queue deleted or tried to, but its own and those of downloads

    // free: besides what always stays free. The app's own files take some of it.
    explicit Stick(uint64_t free) {
        world.files.space = rb::spareBytes + free;
        world.put(iso + "Bystander [ULES-00009].iso", an_iso("ULES-00009", 200000));
        world.put(eboots + "Homebrew/EBOOT.PBP", an_eboot("MG"));
        world.put(eboots + "SAVEBRIDGE/EBOOT.PBP", an_eboot("EG", "ULUS99999"));
        world.put(eboots + "ARK_01234/EBOOT.PBP", an_eboot("EG", "ULUS99998"));
        watch();
    }
    void watch() {
        world.files.before = [this](std::string_view call, const std::string& path) { note(call, path); };
    }
    void note(std::string_view call, const std::string& path) {
        if (call.starts_with("remove") && !path.starts_with(data) && !path.ends_with(".part") && !path.ends_with(".old"))
            removed.push_back(path);
    }
    Console* operator->() { return world.operator->(); }

    // The player ticks what is there now.
    void tick(const std::string& path) {
        const std::string drive = path.substr(0, 4);
        rb::Stick stick(world.files);
        const std::atomic<bool> never = false;
        CHECK(stick.scan({{}, drive}, never));
        const auto found = std::ranges::find(stick.games(), path, &rb::Installed::path);
        CHECK(found != stick.games().end());
        if (found != stick.games().end()) ticked.push_back(rb::deletion_of(*found));
    }
    void disc(const std::string& path, size_t size, const std::string& id) {
        world.put(path, an_iso(id, size));
        tick(path);
    }
    void eboot(const std::string& folder, size_t size, const std::string& id) {
        world.put(folder + "/EBOOT.PBP", an_eboot("ME", id) + std::string(size, 'x'));
        world.put(folder + "/KEYS.BIN", "keys");
        world.put(folder + "/DOCUMENT.DAT", "document");
        tick(folder);
    }
    Item game(int id, size_t size) { return ::game(world.http, id, {{"game" + std::to_string(id) + ".sfc", bytes(size, id)}}, retro); }
    // A PSP disc, or its new version.
    Item psp(int id, const std::string& name, const std::string& content, bool replace) {
        Item item = ::game(world.http, id, {{name, content}}, iso);
        item.rom.platformSlug = "psp";
        item.rom.fsName = name;
        item.replace = replace;
        return item;
    }
    void add(std::vector<Item> items) { world->queue.add(std::move(items), std::exchange(ticked, {})); }
    // This call for this path fails, once.
    void fail_once(const std::string& name, const std::string& wanted) {
        world.files.before = [this, name, wanted, done = false](std::string_view call, const std::string& path) mutable {
            note(call, path);
            if (done || call != name || path != wanted) return;
            done = true;
            world.files.failAt = world.files.calls + 1;
        };
    }

    // Everything but the app's own files.
    Drive drive() const {
        Drive found;
        for (const auto& [path, file] : world.files.files)
            if (!path.starts_with(data)) found[path] = file.data;
        return found;
    }
    // The drive as it was before, without these and with the finished games.
    Drive after(Drive before, const Strings& gone, const std::vector<Item>& there) const {
        std::erase_if(before, [&](const auto& file) {
            return std::ranges::any_of(gone, [&](const std::string& path) { return file.first == path || file.first.starts_with(path + "/"); });
        });
        for (const Item& item : there)
            for (size_t i = 0; i < item.place.files.size(); ++i)
                before[item.place.files[i].second.folder + "/" + item.place.files[i].second.name] = world.http.served.at(address(item, i)).content;
        return before;
    }
    // What queue.tsv has.
    std::vector<Deletion> saved() const {
        rb::Entries entries;
        bool paused = false;
        std::vector<Deletion> deletions;
        const std::string text = world.content(queueFile);
        if (text != "nothing there") CHECK(rb::from_text(text, entries, paused, &deletions) == rb::Loaded::All);
        return deletions;
    }
    // Saves the changes and downloads nothing.
    void save() {
        const rb::Account account = std::exchange(world->account, {});
        world->run();
        world->account = account;
    }
};

const std::string a = iso + "a.iso", b = iso + "Cat/b.iso", c = iso + "c.iso", e = eboots + "SLUS00001";

}  // namespace

TEST(one_at_a_time_and_only_when_it_is_needed) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.disc(b, 60000, "ULUS-00002");
    const Item first = stick.game(1, 45000), second = stick.game(2, 45000);
    const Drive before = stick.drive();
    stick.world.http.onFetch = [&] {
        // Each download asks for its file first, and gets it after the deletion.
        const size_t asked = stick.world.http.fetches.size();
        CHECK(stick.world.has(a) == (asked < 2) && stick.world.has(b) == (asked < 4));
    };
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        stick.note(call, path);
        if (call == "remove" && path == b) CHECK(stick->state("1") == State::Ready && stick.saved().size() == 1 && stick.saved()[0].started);
    };
    stick.add({first, second});
    stick->run();
    CHECK(stick->all_ready() && stick.removed == (Strings{a, b}) && stick.drive() == stick.after(before, {a, b}, {first, second}));
    CHECK(stick.saved().empty());
}

TEST(nothing_goes_while_there_is_space) {
    Stick stick(200000);
    stick.disc(a, 50000, "ULUS-00001");
    const Item first = stick.game(1, 45000), second = stick.game(2, 45000);
    const Drive before = stick.drive();
    stick.add({first, second});
    stick->run();
    CHECK(stick->all_ready() && stick.removed.empty() && stick.drive() == stick.after(before, {}, {first, second}));
    CHECK(stick.saved().empty());
}

TEST(the_ticked_order_counts_and_no_other_game_goes) {
    Stick stick(10000);
    stick.disc(b, 40000, "ULUS-00002");
    stick.eboot(e, 40000, "SLUS00001");
    stick.disc(a, 90000, "ULUS-00001");
    stick.world.put(c, an_iso("ULUS-00003", 90000));
    const Item game = stick.game(1, 80000);
    const Drive before = stick.drive();
    stick.add({game});
    stick->run();
    CHECK(stick->all_ready() && stick.removed == (Strings{b, e + "/EBOOT.PBP", e + "/KEYS.BIN", e + "/DOCUMENT.DAT", e}));
    CHECK(stick.drive() == stick.after(before, {b, e}, {game}));
}

TEST(what_is_not_the_ticked_game_any_more_is_left_alone) {
    const std::vector<std::pair<const char*, std::function<void(World&)>>> changes = {
        {"another size", [](World& world) { world.put(a, an_iso("ULUS-00001", 50001)); }},
        {"gone", [](World& world) { world.files.files.erase(a); }},
        {"another id", [](World& world) { world.put(a, an_iso("ULUS-00007", 50000)); }},
        {"no id", [](World& world) { world.put(a, an_iso("nothing", 50000)); }},
        {"a folder", [](World& world) {
             world.files.files.erase(a);
             world.put(a + "/x.iso", an_iso("ULUS-00001", 50000));
         }},
    };
    for (const auto& [what, change] : changes)
        for (const bool enough : {true, false}) {
            Stick stick(10000);
            stick.disc(a, 50000, "ULUS-00001");
            if (enough) stick.disc(b, 60000, "ULUS-00002");
            change(stick.world);
            const Item game = stick.game(1, 45000);
            const Drive before = stick.drive();
            stick.add({game});
            stick->run();
            const bool good = enough ? stick->all_ready() && stick.removed == Strings{b} && stick.drive() == stick.after(before, {b}, {game})
                                     : stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before;
            if (!good) std::printf("  %s, %d\n", what, enough);
            CHECK(good && stick.saved().empty());
        }
}

TEST(a_disc_that_cannot_be_read_is_left_alone) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        stick.note(call, path);
        if (call == "read" && path == a) stick.world.files.failAt = stick.world.files.calls + 1;
    };
    const Drive before = stick.drive();
    stick.add({stick.game(1, 45000)});
    stick->run();
    CHECK(stick->reason("1") == noSpace && stick.drive() == before && stick.saved().size() == 1);
    // It may be readable later.
    stick.watch();
    stick->queue.resume("1");
    stick->run();
    CHECK(stick->all_ready() && stick.removed == Strings{a});
}

TEST(games_without_an_id) {
    Stick stick(10000);
    stick.disc(iso + "plain.cso", 50000, "");
    stick.disc(iso + "none.iso", 50000, "nothing");
    const Item game = stick.game(1, 90000);
    const Drive before = stick.drive();
    stick.add({game});
    stick->run();
    CHECK(stick->all_ready() && stick.drive() == stick.after(before, {iso + "plain.cso", iso + "none.iso"}, {game}));
}

TEST(when_all_together_are_not_enough_nothing_goes) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.disc(b, 60000, "ULUS-00002");
    const Item large = stick.game(1, 125000), small = stick.game(2, 45000);
    const Drive before = stick.drive();
    stick.add({large, small});
    stick->run();
    CHECK(stick->reason("1") == noSpace && stick->state("2") == State::Ready && stick.removed == Strings{a});
    CHECK(stick.drive() == stick.after(before, {a}, {small}));
    // The one that needs attention can still need the other.
    CHECK(stick.saved().size() == 1 && !stick.saved()[0].started);
}

TEST(all_files_of_a_download_count) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    const Item two = game(stick.world.http, 1, {{"1.sfc", bytes(40000, 1)}, {"2.sfc", bytes(40000, 2)}}, retro);
    const Drive before = stick.drive();
    stick.add({two});
    stick->run();
    CHECK(stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before);
}

TEST(an_eboot_folder_that_changed_is_left_alone) {
    const std::vector<std::pair<const char*, std::function<void(World&)>>> changes = {
        {"a new file", [](World& world) { world.put(e + "/SAVE.BIN", "mine"); }},
        {"a new folder", [](World& world) { world.put(e + "/more/file", "mine"); }},
        {"a folder as KEYS.BIN", [](World& world) {
             world.files.files.erase(e + "/KEYS.BIN");
             world.put(e + "/KEYS.BIN/file", "mine");
         }},
        {"without EBOOT.PBP", [](World& world) { world.files.files.erase(e + "/EBOOT.PBP"); }},
        {"another id", [](World& world) { world.put(e + "/EBOOT.PBP", an_eboot("ME", "SLUS00002") + std::string(50000, 'x')); }},
        {"another title", [](World& world) { world.put(e + "/EBOOT.PBP", an_eboot("ME", "SLUS00001", "Gamma") + std::string(50000, 'x')); }},
        {"a program", [](World& world) { world.put(e + "/EBOOT.PBP", an_eboot("MG", "SLUS00001") + std::string(50000, 'x')); }},
        {"another size", [](World& world) { world.put(e + "/DOCUMENT.DAT", "documents"); }},
    };
    for (const auto& [what, change] : changes) {
        Stick stick(10000);
        stick.eboot(e, 50000, "SLUS00001");
        change(stick.world);
        const Drive before = stick.drive();
        stick.add({stick.game(1, 45000)});
        stick->run();
        const bool good = stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before && stick.saved().empty();
        if (!good) std::printf("  %s\n", what);
        CHECK(good);
    }
}

TEST(a_file_that_comes_while_the_folder_is_deleted_stays) {
    Stick stick(10000);
    stick.eboot(e, 50000, "SLUS00001");
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "remove" && path == e + "/EBOOT.PBP") stick.world.put(e + "/SAVE.BIN", "mine");
    };
    stick.add({stick.game(1, 45000)});
    stick->run();
    for (int i = 0; i < 40; ++i) stick->run();
    CHECK(stick->all_ready() && stick.world.content(e + "/SAVE.BIN") == "mine" && stick.saved().empty());
}

// ---- Power loss

TEST(a_power_loss_at_every_call) {
    int calls = 0;
    const auto run = [&](int losePowerAt, bool done) {
        Stick stick(10000);
        stick.eboot(e, 50000, "SLUS00001");
        stick.disc(a, 50000, "ULUS-00001");
        stick.disc(b, 50000, "ULUS-00002");
        const std::vector<Deletion> all = stick.ticked;
        const Item game = stick.game(1, 95000);
        const Drive before = stick.drive();
        const int first = stick.world.files.calls;
        stick.add({game});
        stick.world.http.chunk = 20000;
        if (losePowerAt > 0) stick.world.files.losePowerAt = first + losePowerAt;
        stick.world.files.lastCallDone = done;
        stick->run();
        if (losePowerAt == 0) calls = stick.world.files.calls - first;
        stick.world.files.restart();

        // Only what was started can be missing. Its rest goes also without the server, but a whole game stays.
        std::vector<Deletion> started = stick.saved();
        std::erase_if(started, [](const Deletion& one) { return !one.started; });
        CHECK(started.size() <= 1);
        const bool whole = !started.empty() && (stick.world.has(started[0].path) || stick.world.has(started[0].path + "/EBOOT.PBP"));
        stick.world.http.fetches.clear();
        stick.world.start();
        stick->account = {};
        ++stick.world.clock;
        stick->run();
        for (const Deletion& one : started) CHECK((stick.after(stick.drive(), {one.path}, {}) != stick.drive()) == whole);
        const std::vector<Deletion> left = stick.saved();
        CHECK(std::ranges::none_of(left, &Deletion::started) && stick.world.http.fetches.empty());
        for (const Deletion& one : left) CHECK(stick.after(stick.drive(), {one.path}, {}) != stick.drive());

        stick->account = Console::signed_in();
        if (stick->queue.items().empty()) {
            stick.ticked = all;
            stick.add({game});
        }
        for (int i = 0; i < 20; ++i) {
            ++stick.world.clock;
            stick->run();
        }
        CHECK(stick->all_ready() && stick.saved().empty() && stick.drive() == stick.after(before, {e, a}, {game}));
    };
    run(0, false);
    CHECK(calls > 60);
    for (const bool done : {false, true})
        for (int at = 1; at <= calls && !check::failed; ++at) {
            run(at, done);
            if (check::failed) std::printf("  call %d of %d, done %d\n", at, calls, done);
        }
}

namespace {

// Turns the console off as soon as this file or folder is to be deleted, and on again.
void lose_power_at(Stick& stick, const std::string& path) {
    stick.world.files.before = [&stick, path](std::string_view call, const std::string& at) {
        if (call.starts_with("remove") && at == path) stick.world.files.losePowerAt = stick.world.files.calls + 1;
    };
    stick->run();
    CHECK(stick.saved().size() == 1 && stick.saved()[0].started);
    stick.world.files.restart();
    stick.watch();
    stick.world.start();
    stick->account = {};
}

}  // namespace

TEST(the_rest_of_a_started_game_goes_only_when_it_is_only_that) {
    for (const std::string file : {"", "/SAVE.BIN", "/EBOOT.PBP", "/EBOOT.PBP.part"}) {
        Stick stick(10000);
        stick.eboot(e, 50000, "SLUS00001");
        stick.add({stick.game(1, 45000)});
        lose_power_at(stick, e + "/KEYS.BIN");
        CHECK(!stick.world.has(e + "/EBOOT.PBP"));
        // The player put something there meanwhile, such as another game.
        if (!file.empty()) stick.world.put(e + file, an_eboot("ME", "SLUS00001"));
        const Drive before = stick.drive();
        stick->run();
        CHECK(stick.drive() == (file.empty() ? stick.after(before, {e}, {}) : before) && stick.saved().empty());
    }
}

TEST(a_whole_game_whose_deletion_was_started_waits_until_it_is_needed) {
    for (const bool cancelled : {true, false})
        for (const bool disc : {true, false}) {
            Stick stick(10000);
            if (disc) stick.disc(a, 50000, "ULUS-00001");
            else stick.eboot(e, 50000, "SLUS00001");
            const Item game = stick.game(1, 45000);
            const Drive before = stick.drive();
            stick.add({game});
            lose_power_at(stick, disc ? a : e + "/EBOOT.PBP");
            if (cancelled) stick->queue.remove("1");
            stick->run();
            CHECK(stick.drive() == before && stick.removed.empty());
            CHECK(cancelled ? stick.saved().empty() : stick.saved().size() == 1 && !stick.saved()[0].started);
            stick->account = Console::signed_in();
            stick->run();
            CHECK(stick.drive() == (cancelled ? before : stick.after(before, {disc ? a : e}, {game})) && stick.saved().empty());
        }
}

TEST(a_whole_game_that_changed_after_a_power_loss_stays) {
    for (const bool same : {true, false}) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        stick.add({stick.game(1, 45000)});
        lose_power_at(stick, a);
        if (!same) stick.world.put(a, an_iso("ULUS-00007", 50000));
        const Drive before = stick.drive();
        stick->account = Console::signed_in();
        stick->run();
        CHECK(stick->state("1") == (same ? State::Ready : State::NeedsAttention) && stick.world.has(a) == !same);
        CHECK(stick.saved().empty() && (same || stick.drive() == before));
    }
}

TEST(a_game_that_could_not_be_deleted_is_as_before) {
    // Its first file stays, so the player can still take everything back.
    for (const bool disc : {true, false})
        for (const int then : {0, 1, 2}) {
            Stick stick(10000);
            if (disc) stick.disc(a, 50000, "ULUS-00001");
            else stick.eboot(e, 50000, "SLUS00001");
            const std::string first = disc ? a : e, file = disc ? a : e + "/EBOOT.PBP";
            if (then == 1) stick.disc(b, 60000, "ULUS-00002");
            const Item game = stick.game(1, 45000);
            const Drive before = stick.drive();
            stick.add({game});
            stick.fail_once("remove", file);
            stick->run();
            if (then == 1) {  // the next ticked game made enough space
                CHECK(stick->all_ready() && stick.drive() == stick.after(before, {b}, {game}) && stick.saved().empty());
            } else {
                CHECK(stick->reason("1") == noSpace && stick.saved().size() == 1 && !stick.saved()[0].started);
                if (then == 0) stick->queue.remove("1");
                else stick->queue.resume("1");
            }
            const Drive now = stick.drive();
            if (then == 1) stick.world.start();
            for (int i = 0; i < 100; ++i) stick->run();
            CHECK(stick.drive() == (then == 2 ? stick.after(before, {first}, {game}) : now) && stick.saved().empty());
        }
}

TEST(a_started_game_that_is_downloaded_again_stays) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.add({stick.game(1, 45000)});
    lose_power_at(stick, a);
    const Drive before = stick.drive();
    stick->queue.add({stick.psp(2, "a.iso", an_iso("ULUS-00001", 50000), true)});
    stick->run();
    stick->account = Console::signed_in();
    stick->run();
    CHECK(stick.world.content(a) == before.at(a) && stick->reason("1") == noSpace && stick->reason("2") == noSpace);
}

TEST(a_game_that_cannot_be_deleted_is_tried_again_later) {
    Stick stick(10000);
    stick.eboot(e, 50000, "SLUS00001");
    stick.disc(a, 50000, "ULUS-00001");
    bool fails = true;
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        stick.note(call, path);
        if (fails && call == "remove" && path == e + "/KEYS.BIN") stick.world.files.failAt = stick.world.files.calls + 1;
    };
    const Item game = stick.game(1, 45000);
    const Drive before = stick.drive();
    stick.add({game});
    stick->run();
    // The space of its EBOOT.PBP was enough.
    CHECK(stick->all_ready() && stick.world.has(a) && stick.world.has(e + "/KEYS.BIN"));
    CHECK(stick.saved().size() == 1 && stick.saved()[0].started && stick.saved()[0].path == e);
    fails = false;
    for (int i = 0; i < 40; ++i) stick->run();
    CHECK(stick.drive() == stick.after(before, {e}, {game}) && stick.saved().empty());
}

// ---- The list

TEST(the_list_ends_with_the_last_download) {
    for (const bool restart : {false, true}) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        const Drive before = stick.drive();
        stick.add({stick.game(1, 45000), stick.game(2, 45000)});
        stick->queue.pause_all();
        stick.save();
        CHECK(stick.saved().size() == 1);
        if (restart) stick.world.start();
        stick->queue.remove("1");
        stick.save();
        CHECK(stick.saved().size() == 1);
        stick->queue.remove("2");
        // Also when another one comes before anything was saved.
        stick->queue.resume_all();
        stick->queue.add({stick.game(3, 45000)});
        stick->run();
        CHECK(stick->reason("3") == noSpace && stick.removed.empty() && stick.drive() == before && stick.saved().empty());
        stick.world.start();
        CHECK(stick.saved().empty());
    }
}

TEST(paused_downloads_and_those_that_need_attention_keep_the_list) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.add({stick.game(1, 45000), stick.game(2, 200000), stick.game(3, 100)});
    stick->queue.pause("1");
    stick->run();
    CHECK(stick->state("1") == State::Paused && stick->reason("2") == noSpace && stick->state("3") == State::Ready);
    CHECK(stick.removed.empty() && stick.saved().size() == 1);
    stick->queue.remove("2");
    stick.world.start();
    stick->queue.remove("2");
    stick->queue.resume("1");
    stick->run();
    CHECK(stick->all_ready() && stick.removed == Strings{a} && stick.saved().empty());
}

TEST(games_without_a_download_are_never_deleted) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.add({});
    stick->queue.add({stick.game(1, 45000)});
    stick->run();
    CHECK(stick->reason("1") == noSpace && stick.removed.empty());
}

TEST(the_last_page_counts) {
    const std::string d = iso + "d.iso";
    for (const int how : {0, 1, 2, 3}) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        stick.add({stick.game(1, 200000)});
        if (how % 2) stick->run();
        CHECK(stick->queue.deletions().size() == 1 && stick->queue.deletions()[0].path == a);
        // Without a page the list stays.
        stick->queue.add({stick.game(2, 300000)});
        CHECK(stick->queue.deletions().size() == 1);
        if (how < 2) {
            stick.disc(d, 60000, "ULUS-00004");
            stick.add({stick.game(3, 45000)});
        } else {
            stick->queue.add({}, {});
            stick->queue.add({stick.game(3, 45000)});
        }
        CHECK(stick->queue.deletions().size() == (how < 2 ? 1 : 0));
        stick->run();
        CHECK(stick.world.has(a) && stick.removed == (how < 2 ? Strings{d} : Strings{}));
        CHECK(stick->state("3") == (how < 2 ? State::Ready : State::NeedsAttention) && stick.saved().empty());
    }
}

TEST(a_page_without_new_downloads) {
    Stick stick(10000);
    const Item game = stick.game(1, 45000);
    stick->queue.add({game});
    stick->run();
    CHECK(stick->reason("1") == noSpace);
    stick.disc(a, 50000, "ULUS-00001");
    stick.add({});
    CHECK(stick->queue.deletions().size() == 1);
    stick->queue.resume("1");
    stick->run();
    CHECK(stick->all_ready() && stick.removed == Strings{a} && stick->queue.deletions().empty());
}

TEST(a_new_page_while_a_game_is_deleted) {
    // When its first file is gone, the rest goes too. A game that is whole is not on the player's list any more, also after
    // a power loss.
    for (const std::string file : {"/EBOOT.PBP", "/KEYS.BIN"})
        for (const bool power : {true, false}) {
            Stick stick(10000);
            stick.eboot(e, 50000, "SLUS00001");
            const Item game = stick.game(1, 45000);
            stick.add({game});
            bool done = false;
            stick.world.files.before = [&](std::string_view call, const std::string& path) {
                if (done || call != "remove" || path != e + file) return;
                done = true;
                stick->queue.add({}, {});
                CHECK(stick->queue.deletions().empty());
                stick->queue.add({stick.game(2, 60000)});
                (power ? stick.world.files.losePowerAt : stick.world.files.failAt) = stick.world.files.calls + 1;
                if (!power) return;
                // As if the changes had been saved right before.
                rb::Entries entries;
                std::vector<Deletion> all;
                bool paused = false;
                rb::from_text(stick.world.content(queueFile), entries, paused, &all);
                CHECK(all.size() == 1 && all[0].started);
                all[0].revoked = true;
                stick.world.put(queueFile, rb::to_text(entries, paused, all));
            };
            stick->run();
            stick.world.files.restart();
            stick.watch();
            stick.world.start();
            for (int i = 0; i < 100; ++i) stick->run();
            CHECK(done && stick.world.has(e + "/EBOOT.PBP") == (file == "/EBOOT.PBP") && stick.world.has(e + "/KEYS.BIN") == (file == "/EBOOT.PBP"));
            CHECK(stick.saved().empty() && stick->state("1") == (file == "/EBOOT.PBP" ? State::NeedsAttention : State::Ready));
        }
}

TEST(short_memory_for_a_page_never_keeps_the_old_ticks) {
    int kept = 0;
    for (int good = 0, done = false; !done; ++good) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        stick.add({stick.game(1, 200000)});
        stick.disc(b, 60000, "ULUS-00002");
        std::vector<Item> items = {stick.game(2, 45000)};
        std::vector<Deletion> ticked = std::exchange(stick.ticked, {});
        try {
            const ShortMemory memory(good);
            stick->queue.add(std::move(items), std::move(ticked));
        } catch (const std::bad_alloc&) {
        }
        done = !ShortMemory::failed();
        const bool added = stick->queue.items().size() == 2, old = std::ranges::contains(stick->queue.deletions(), a, &Deletion::path);
        CHECK(!(added && old) && (!done || (added && stick->queue.deletions().size() == 1)));
        kept += added && !done;
        stick->run();
        CHECK(!added || stick.world.has(a));
    }
    CHECK(kept > 0);
}

TEST(short_memory_anywhere_while_a_game_goes) {
    // At each call to the stick in turn.
    int at = 0;
    for (bool thrown = true; thrown && !check::failed; ++at) {
        Stick stick(10000);
        stick.eboot(e, 50000, "SLUS00001");
        stick.disc(a, 50000, "ULUS-00001");
        stick.world.http.chunk = 20000;
        const Item game = stick.game(1, 45000);
        const Drive before = stick.drive();
        stick.add({game});
        int calls = 0;
        thrown = false;
        stick.world.files.before = [&](std::string_view call, const std::string&) {
            if (calls++ != at || call == "drop") return;
            thrown = true;
            throw std::bad_alloc();
        };
        stick->run();
        thrown = thrown || calls > at;  // a drop that was left out
        for (int i = 0; i < 5; ++i) stick->run();
        CHECK(stick->all_ready() && stick.drive() == stick.after(before, {e}, {game}) && stick.saved().empty());
        if (check::failed) std::printf("  call %d\n", at);
    }
    CHECK(at > 50);
}

TEST(a_list_that_changes_before_the_first_deletion_is_added_up_again) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.disc(b, 60000, "ULUS-00002");
    const std::vector<Deletion> only = {stick.ticked[0]};
    const Drive before = stick.drive();
    int reads = 0;
    stick.world.files.before = [&](std::string_view call, const std::string& path) {
        stick.note(call, path);
        if (call == "read" && path == a && ++reads == 3) stick->queue.add({}, only);
    };
    stick.add({stick.game(1, 100000)});
    stick->run();
    CHECK(reads >= 3 && stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before);
}

TEST(ticked_twice_it_is_in_the_list_once_as_it_is_now) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.add({stick.game(1, 200000)});
    stick->run();
    stick.disc(a, 60000, "ULUS-00007");
    stick.add({stick.game(2, 45000)});
    stick.save();
    CHECK(stick.saved().size() == 1 && stick.saved()[0].key.id == "ULUS00007");
    stick->run();
    CHECK(stick->state("2") == State::Ready && stick.removed == Strings{a});
}

TEST(cancelled_at_the_last_moment_the_game_stays) {
    for (const int what : {0, 1, 2, 3}) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        const Drive before = stick.drive();
        int reads = 0;
        stick.world.files.before = [&](std::string_view call, const std::string& path) {
            stick.note(call, path);
            // The third time is right before it would be deleted.
            if (call != "read" || path != a || ++reads != 3) return;
            if (what == 0) stick->queue.remove("1");
            if (what == 1) stick->queue.pause("1");
            if (what == 2) stick->queue.pause_all();
            if (what == 3) stick->queue.add({stick.psp(2, "a.iso", an_iso("ULUS-00001", 50000), true)});
        };
        stick.add({stick.game(1, 45000)});
        stick->run();
        CHECK(reads >= 3 && stick.removed.empty() && stick.world.content(a) == before.at(a));
    }
}

TEST(the_player_changes_the_list_while_it_is_used) {
    Stick stick(10000);
    std::vector<Deletion> games;
    for (int i = 0; i < 8; ++i) {
        stick.disc(iso + std::to_string(i) + ".iso", 40000, "ULUS-0000" + std::to_string(i));
        games.push_back(stick.ticked.back());
    }
    stick.ticked.clear();
    std::vector<Item> items;
    for (int id = 1; id <= 8; ++id) items.push_back(stick.game(id, 30000));
    const Drive before = stick.drive();
    std::atomic<bool> done = false;
    std::thread player([&] {
        for (size_t i = 0; i < items.size(); ++i) {
            stick->queue.add({items[i]}, {games[i]});
            if (i % 3 == 2) stick->queue.remove(items[i].id);
            (void)stick->queue.items();
        }
        done = true;
    });
    while (!done) stick->run();
    player.join();
    for (int i = 0; i < 3; ++i) stick->run();
    CHECK(stick.saved().empty() || !stick->all_ready());
    // Of what was there only ticked games are gone.
    for (const auto& [path, content] : before)
        CHECK(stick.world.content(path) == content || std::ranges::contains(games, path, &Deletion::path));
}

// ---- The server

TEST(nothing_goes_before_the_server_sends_the_file) {
    const std::vector<std::pair<const char*, FetchEnd>> table = {
        {"offline", FetchEnd::Offline}, {"certificate", FetchEnd::BadCertificate}, {"busy", FetchEnd::ServerBusy},
        {"redirected", FetchEnd::Redirected}, {"missing", FetchEnd::Missing}, {"signed out", FetchEnd::Unauthorized}, {"changed", FetchEnd::Changed}};
    for (const auto& [what, end] : table) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        const Item game = stick.game(1, 45000);
        const Drive before = stick.drive();
        stick.world.http.refuses[address(game)] = end;
        stick.add({game});
        int asked = 0;
        // The player gives up after a while.
        stick->onWait = [&] {
            if (++asked == 100) stick->queue.remove("1");
        };
        stick->run();
        const bool waits = end != FetchEnd::Missing && end != FetchEnd::Unauthorized && end != FetchEnd::Changed;
        bool good = stick.removed.empty() && stick.drive() == before && !stick.world.http.fetches.empty();
        if (waits) good = good && asked > 0;
        if (end == FetchEnd::Missing) good = good && stick->reason("1") == "No longer on the server";
        if (end == FetchEnd::Changed) good = good && stick->reason("1") == "It changed on the server";
        if (end == FetchEnd::Unauthorized) good = good && stick->queue.line() == Line::SignedOut && stick.saved().size() == 1;
        if (!good) std::printf("  %s\n", what);
        CHECK(good);
    }
}

// The server began to send the file, but the request ended for want of memory. Until it sends it again, nothing goes.
TEST(a_request_that_throws_proves_nothing_for_the_next_one) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    const Item game = stick.game(1, 45000);
    const Drive before = stick.drive();
    int thrown = 0;
    stick.world.http.onRefusal = [&] {
        if (thrown++ > 0) return;
        stick.world.http.next.assign(3, FetchEnd::Offline);
        throw std::bad_alloc();
    };
    stick->onWait = [&] { CHECK(stick.removed.empty() && stick.drive() == before); };
    stick.add({game});
    stick->run();
    CHECK(thrown == 2 && stick.world.http.next.empty());
    CHECK(stick->all_ready() && stick.removed == Strings{a} && stick.drive() == stick.after(before, {a}, {game}));
}

TEST(offline_at_the_start_the_game_goes_once_the_server_is_back) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    const Item game = stick.game(1, 45000);
    const Drive before = stick.drive();
    stick.world.http.next = {FetchEnd::Offline, FetchEnd::Offline, FetchEnd::Offline, FetchEnd::Offline};
    int rejoins = 0;
    stick->queue.on_rejoin([&] { ++rejoins; });
    stick->onWait = [&] { CHECK(stick.removed.empty()); };
    stick.add({game});
    stick->run();
    CHECK(rejoins == 1 && stick->all_ready() && stick.drive() == stick.after(before, {a}, {game}));
}

TEST(the_server_is_asked_once_for_several_games) {
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.disc(b, 60000, "ULUS-00002");
    const Item game = stick.game(1, 100000);
    stick.add({game});
    stick->run();
    const auto& fetches = stick.world.http.fetches;
    CHECK(stick->all_ready() && stick.removed == (Strings{a, b}) && fetches.size() == 2);
    if (fetches.size() != 2) return;
    CHECK(fetches[0].url == fetches[1].url && fetches[0].bearer == token && fetches[0].offset == 0 && fetches[1].offset == 0);
}

TEST(a_download_that_was_begun_goes_on_after_the_deletion) {
    Stick stick(60000);
    stick.world.http.chunk = 10000;
    const Item game = stick.game(1, 90000);
    stick.disc(a, 50000, "ULUS-00001");
    stick.world.files.space += 50000;
    stick.world.http.onChunk = [&](size_t sent) {
        if (sent == 40000) stick->stop = true;
    };
    stick.add({game});
    stick->run();
    stick.world.http.onChunk = {};
    stick.world.files.space = rb::spareBytes + 10000;
    stick->stop = false;
    stick->run();
    CHECK(stick->all_ready() && stick.world.complete(game) && stick.removed == Strings{a});
    CHECK(stick.world.http.fetches.size() == 3 && stick.world.http.fetches[2].offset == 40000);
}

// ---- Games of downloads

TEST(the_game_that_a_download_replaces_is_never_deleted_for_it) {
    const std::string fresh = an_iso("ULUS-00001", 55000);
    // Its new version gets another name, in the same folder or in another one: the id says that it is the same game.
    for (const std::string& old : {a, iso + "Cat/old name.iso"}) {
        Stick stick(10000);
        stick.disc(old, 50000, "ULUS-00001");
        const Drive before = stick.drive();
        stick.add({stick.psp(1, "a [ULUS-00001].iso", fresh, true)});
        stick->run();
        CHECK(stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before);
    }
    Stick stick(10000);
    stick.disc(a, 50000, "ULUS-00001");
    const Drive before = stick.drive();
    stick.add({stick.psp(1, "A.ISO", an_iso("", 55000), true), stick.game(2, 45000)});
    stick->run();
    CHECK(stick->reason("1") == noSpace && stick->reason("2") == noSpace && stick.removed.empty() && stick.drive() == before);
}

TEST(a_game_that_must_stay_counts_for_no_space) {
    // Both together would be enough, but a waiting download is to replace the second one.
    Stick stick(10000);
    stick.disc(b, 50000, "ULUS-00002");
    stick.disc(a, 50000, "ULUS-00001");
    const Drive before = stick.drive();
    stick.add({stick.game(1, 90000), stick.psp(2, "a.iso", an_iso("ULUS-00001", 250000), true)});
    stick->run();
    CHECK(stick->reason("1") == noSpace && stick->reason("2") == noSpace && stick.removed.empty() && stick.drive() == before);
}

TEST(what_a_download_has_put_there_is_not_the_ticked_game) {
    // The new file has the same name, size and id.
    Stick stick(70000);
    stick.disc(a, 50000, "ULUS-00001");
    const Item same = stick.psp(1, "a.iso", an_iso("ULUS-00001", 50000), true);
    stick.world.http.chunk = 20000;
    stick.add({same, stick.game(2, 100000)});
    stick->run();
    CHECK(stick->state("1") == State::Ready && stick->reason("2") == noSpace);
    CHECK(stick.removed.empty() && stick.world.complete(same) && stick.saved().empty());
}

// The app goes on running meanwhile.
TEST(the_stick_is_out_at_every_call) {
    int calls = 0;
    for (int at = 0; at <= calls; ++at) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        stick.eboot(e, 60000, "SLUS00001");
        stick.disc(c, 70000, "ULUS-00003");
        const Item game = stick.game(1, 80000);
        const Drive before = stick.drive();
        const auto seconds = [&](int count) {
            for (int i = 0; i < count; ++i) {
                stick->run();
                ++stick.world.clock;
            }
        };
        stick.add({game});
        stick.world.http.chunk = 20000;
        stick.world.files.calls = 0;
        stick.world.files.losePowerAt = at;
        seconds(3);
        const State state = stick->state("1");
        CHECK(state == State::Ready || (state == State::Waiting && stick->reason("1") == "The memory stick isn't there"));
        CHECK(stick.world.http.fetches.size() < 10);
        stick.world.files.restart();
        seconds(3);
        CHECK(stick->state("1") == State::Ready && stick.drive() == stick.after(before, {a, e}, {game}));
        if (at == 0) calls = stick.world.files.calls;
        CHECK(calls > 60);
        if (check::failed) {
            std::printf("  the stick was out at call %d\n", at);
            return;
        }
    }
}

TEST(a_power_loss_while_a_download_replaces_a_ticked_game) {
    std::string fresh = an_iso("ULUS-00001", 50000);
    fresh.back() = 'n';
    int calls = 0;
    const auto run = [&](int losePowerAt, bool done) {
        Stick stick(70000);
        stick.disc(a, 50000, "ULUS-00001");
        const Item same = stick.psp(1, "a.iso", fresh, true), large = stick.game(2, 100000);
        stick.world.http.chunk = 20000;
        const int first = stick.world.files.calls;
        stick.add({same, large});
        if (losePowerAt > 0) stick.world.files.losePowerAt = first + losePowerAt;
        stick.world.files.lastCallDone = done;
        stick->run();
        if (losePowerAt == 0) calls = stick.world.files.calls - first;
        stick.world.files.restart();
        stick.world.start(20000);
        if (stick->queue.items().empty()) stick->queue.add({same, large});
        for (int i = 0; i < 20; ++i) {
            ++stick.world.clock;
            stick->run();
        }
        CHECK(stick->state("1") == State::Ready && stick->reason("2") == noSpace && stick.world.complete(same) && stick.saved().empty());
    };
    run(0, false);
    CHECK(calls > 40);
    for (const bool done : {false, true})
        for (int at = 1; at <= calls && !check::failed; ++at) run(at, done);
}

TEST(a_finished_download_can_be_ticked) {
    Stick stick(60000);
    const Item done = stick.psp(1, "a.iso", an_iso("ULUS-00001", 50000), false);
    stick.world.http.chunk = 20000;
    stick->queue.add({done});
    stick->run();
    stick.tick(a);
    stick.add({stick.game(2, 45000)});
    stick->run();
    CHECK(stick->state("2") == State::Ready && stick.removed == Strings{a});
}

TEST(only_games_on_the_drive_of_the_download) {
    Stick stick(10000);
    const std::string other = "ef0:/ISO/a.iso";
    stick.disc(other, 50000, "ULUS-00001");
    stick.disc(b, 50000, "ULUS-00002");
    stick.add({stick.game(1, 45000)});
    stick->run();
    CHECK(stick->all_ready() && stick.removed == Strings{b});
    Stick alone(10000);
    alone.disc(other, 50000, "ULUS-00001");
    alone.add({alone.game(1, 45000)});
    alone->run();
    CHECK(alone->reason("1") == noSpace && alone.removed.empty());
}

TEST(space_for_the_game_in_a_zip) {
    for (const size_t size : {90000, 180000}) {
        Stick stick(10000);
        stick.disc(a, 50000, "ULUS-00001");
        stick.disc(b, 60000, "ULUS-00002");
        const std::string rom(size, 'x'), zip = zip_of({{"x.sfc", rom}});
        Item item = game(stick.world.http, 1, {{"Game.zip", zip}}, retro);
        item.place.files[0].second.check = rb::Check::SizeOnly;
        item.place.files[0].second.gameFolder = "ms0:/ROMs/snes";
        Drive before = stick.drive();
        // The zip itself fits.
        stick.world.http.onFetch = [&] { CHECK(stick.removed.empty()); };
        stick.add({item});
        stick->run();
        if (size == 90000) {
            before = stick.after(before, {a, b}, {});
            before[retro + "Game.sfc"] = rom;
            CHECK(stick->all_ready() && stick.removed == (Strings{a, b}) && stick.saved().empty());
        } else {
            before[retro + "Game.zip.part"] = zip;
            CHECK(stick->reason("1") == noSpace && stick.removed.empty());
        }
        CHECK(stick.drive() == before);
    }
}

TEST(a_zip_whose_game_cannot_fit_costs_no_game) {
    // The zip takes 30 KB, and its game is taken to need 60 KB more.
    for (const bool enough : {false, true}) {
        Stick stick(10000);
        stick.disc(a, 52000, "ULUS-00001");
        if (enough) stick.disc(b, 40000, "ULUS-00002");
        const std::string rom = bytes(30000, 7), zip = zip_of({{"x.sfc", rom, 0}});
        Item item = game(stick.world.http, 1, {{"Game.zip", zip}}, retro);
        item.place.files[0].second.check = rb::Check::SizeOnly;
        item.place.files[0].second.gameFolder = "ms0:/ROMs/snes";
        Drive before = stick.drive();
        stick.add({item});
        stick->run();
        if (enough) {
            before = stick.after(before, {a}, {});
            before[retro + "Game.sfc"] = rom;
            CHECK(stick->all_ready() && stick.removed == Strings{a});
        } else {
            CHECK(stick->reason("1") == noSpace && stick.removed.empty() && stick.world.http.fetches.empty());
        }
        CHECK(stick.drive() == before);
    }
}

TEST(a_zip_and_its_game_each_need_a_game_to_go) {
    Stick stick(10000);
    stick.disc(a, 40000, "ULUS-00001");
    stick.disc(b, 60000, "ULUS-00002");
    const std::string rom = bytes(33000, 7), zip = zip_of({{"x.sfc", rom, 0}});
    Item item = game(stick.world.http, 1, {{"Game.zip", zip}}, retro);
    item.place.files[0].second.check = rb::Check::SizeOnly;
    item.place.files[0].second.gameFolder = "ms0:/ROMs/snes";
    Drive before = stick.after(stick.drive(), {a, b}, {});
    before[retro + "Game.sfc"] = rom;
    stick.world.http.onFetch = [&] { CHECK(stick.world.has(b)); };
    stick.add({item});
    stick->run();
    CHECK(stick->all_ready() && stick.removed == (Strings{a, b}) && stick.drive() == before);
}

// ---- queue.tsv

namespace {

// A queue.tsv written by hand with this deletion.
void write_by_hand(Stick& stick, const Item& item, const Deletion& deletion) {
    rb::Entries entries;
    entries.push_back(std::make_unique<rb::Entry>());
    entries[0]->item = item;
    entries[0]->item.origin = server;
    entries[0]->parts.resize(item.place.files.size());
    stick.world.put(queueFile, rb::to_text(entries, false, {deletion}));
    stick.world.start();
}

}  // namespace

TEST(paths_by_hand_that_no_ticked_game_has) {
    const std::vector<std::pair<OnStick, std::string>> table = {
        {OnStick::Disc, "ms0:/ROMs/a.iso"},          {OnStick::Disc, "ms0:/a.iso"},
        {OnStick::Disc, "ms0:/ISO/../ROMs/a.iso"},   {OnStick::Disc, "ms0:/ISO/./a.iso"},
        {OnStick::Disc, "ms0:/ISO//a.iso"},          {OnStick::Disc, "ms0:/ISO/x/y/a.iso"},
        {OnStick::Disc, "ms0:/ISO/VIDEO/a.iso"},     {OnStick::Disc, "ms0:/ISO/a.txt"},
        {OnStick::Disc, "ms0:/ISO/"},                {OnStick::Disc, "ms0:/ISO"},
        {OnStick::Disc, ""},                         {OnStick::Disc, "ms0:/PSP/GAME/a.iso"},
        {OnStick::Disc, "flash0:/ISO/a.iso"},        {OnStick::Disc, "/ISO/a.iso"},
        {OnStick::Disc, "ms0:/ISO/SaveBridge.iso"},  {OnStick::Disc, "ms0:/ISO/CAT_APPS/a.iso"},
        {OnStick::Eboot, "ms0:/PSP/GAME"},           {OnStick::Eboot, "ms0:/PSP/GAME/"},
        {OnStick::Eboot, "ms0:/PSP/GAME/.."},        {OnStick::Eboot, "ms0:/PSP/GAME/x/.."},
        {OnStick::Eboot, "ms0:/PSP/GAME/x/"},        {OnStick::Eboot, "ms0:/PSP/SAVEDATA/ULUS00001"},
        {OnStick::Eboot, "ms0:/PSP/GAME/SAVEBRIDGE"}, {OnStick::Eboot, "ms0:/PSP/GAME/ROMMBRIDGE"},
        {OnStick::Eboot, "ms0:/PSP/GAME/ROMMBRIDGE/data"}, {OnStick::Eboot, "ms0:/PSP/GAME/ARK_01234"},
        {OnStick::Eboot, "ms0:/PSP/GAME/CAT_UTILITIES/x"}, {OnStick::Eboot, "ms0:/PSP/GAME/cat_emulators/x"},
        {OnStick::Eboot, "ms0:/ISO/x"},              {OnStick::Eboot, "ms0:/PSP/GAME/x/y/z"},
    };
    for (const auto& [kind, path] : table)
        for (const bool started : {false, true}) {
            Stick stick(10000);
            const std::string content = kind == OnStick::Disc ? an_iso("ULUS-00001", 50000) : an_eboot("EG", "ULUS00001") + std::string(50000, 'x');
            const std::string file = kind == OnStick::Disc ? path : path + "/EBOOT.PBP";
            stick.world.put(file, content);
            const Item item = stick.game(1, 45000);
            write_by_hand(stick, item, {kind, path, content.size(), started, {"ULUS00001", ""}, "Alpha"});
            const Drive before = stick.drive();
            stick->run();
            const bool good = stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before && stick.world.has(file) &&
                              stick.saved().empty();
            if (!good) std::printf("  %s, started %d\n", path.c_str(), started);
            CHECK(good);
        }
}

TEST(a_program_by_hand_is_checked_on_the_stick) {
    // The names are good, but the scan would list neither: a program, and a folder in a game's.
    for (const std::string& path : {eboots + "Homebrew", eboots + "Game/Inner"})
        for (const bool started : {false, true}) {
            Stick stick(10000);
            stick.world.put(eboots + "Homebrew/EBOOT.PBP", an_eboot("MG") + std::string(50000, 'x'));
            stick.world.put(eboots + "Game/EBOOT.PBP", an_eboot("ME"));
            stick.world.put(eboots + "Game/Inner/EBOOT.PBP", an_eboot("ME") + std::string(50000, 'x'));
            write_by_hand(stick, stick.game(1, 45000),
                          {OnStick::Eboot, path, stick.world.content(path + "/EBOOT.PBP").size(), started, {}, "Alpha"});
            const Drive before = stick.drive();
            stick->run();
            CHECK(stick->reason("1") == noSpace && stick.removed.empty() && stick.drive() == before && stick.saved().empty());
        }
}

TEST(deletions_in_the_file) {
    World world;
    rb::Entries entries, read;
    entries.push_back(std::make_unique<rb::Entry>());
    entries[0]->item = game(world.http, 1);
    entries[0]->item.place.files[0].second.folder = "ms0:/ROMs/snes";
    entries[0]->parts.resize(1);
    const std::vector<Deletion> all = {{OnStick::Disc, iso + "tab\there.iso", 1ull << 31, false, {"ULUS00001", "tab\there"}, "tab here"},
                                       {OnStick::Eboot, "ef0:/PSP/GAME/Cat/x", 5, true, {}, ""},
                                       {OnStick::Disc, "ms0:/ISO/y.cso", 6, true, {}, "y", true}};
    std::vector<Deletion> found = all;
    bool paused = false;
    // Without them the file is as it was before there were any.
    const std::string old = rb::to_text(entries, false), text = rb::to_text(entries, false, all);
    CHECK(old.find("delete") == old.npos && rb::from_text(old, read, paused, &found) == rb::Loaded::All && read.size() == 1 && found.empty());
    CHECK(rb::from_text(text, read, paused, &found) == rb::Loaded::All && read.size() == 1 && found == all);
    // No changed byte gives another deletion.
    for (size_t at = text.find("delete"); at < text.size(); ++at) {
        std::string damaged = text;
        damaged[at] ^= 1;
        (void)rb::from_text(damaged, read, paused, &found);
        CHECK(found.size() < all.size() || found == all);
        for (const Deletion& one : found) CHECK(std::ranges::contains(all, one));
        CHECK(read.size() == 1);
    }
}

// ---- Which game a download is, after a restart

namespace {

// A new copy of a ticked game, under names that only the server's own name or the id in its EBOOT.PBP connect with it.
Item new_copy(Stick& stick, bool disc) {
    if (disc) {
        Item item = stick.psp(1, "Alpha.iso", an_iso("ULUS-00001", 45000), false);
        item.rom.fsName = "Alpha [ULUS-00001].iso";
        return item;
    }
    Item item = ::game(stick.world.http, 1, {{"EBOOT.PBP", an_eboot("ME", "SLUS00001") + bytes(45000, 1)}}, eboots + "Alpha/");
    item.rom.platformSlug = "psx";
    item.rom.fsName = "Alpha";
    item.place.files[0].first.discId = "SLUS00001";
    return item;
}
// The records of queue.tsv with this word, each with the empty line before it.
std::string without(std::string text, const std::string& word) {
    for (size_t at; (at = text.find("\n\n" + word + "\t")) != text.npos;) text.erase(at + 1, text.find('\n', at + 2) - at);
    return text;
}

}  // namespace

TEST(after_a_restart_a_download_is_still_the_same_game) {
    for (const bool disc : {true, false}) {
        Stick stick(100000);
        if (disc) stick.disc(a, 50000, "ULUS-00001");
        else stick.eboot(e, 50000, "SLUS00001");
        stick.disc(b, 60000, "ULUS-00002");
        const Item item = new_copy(stick, disc);
        const Drive before = stick.drive();
        stick.add({item});
        stick.world.http.onChunk = [&](size_t sent) {
            if (sent >= 20000) stick->stop = true;
        };
        stick->run();
        stick.world.http.onChunk = {};
        const rb::Place& place = item.place.files[0].second;
        CHECK(stick->state("1") == State::Waiting && stick.world.has(place.folder + "/" + place.name + ".part"));
        stick.world.files.space = rb::spareBytes + 5000;
        stick.world.start();
        for (int i = 0; i < 3; ++i) stick->run();
        CHECK(stick->all_ready() && stick.removed == Strings{b} && stick.drive() == stick.after(before, {b}, {item}));
    }
}

TEST(a_download_whose_names_are_lost_keeps_its_console) {
    for (const bool disc : {true, false})
        for (const bool damaged : {true, false}) {
            Stick stick(1000000);
            // The stick has the same game under another name, which only the id in it tells.
            if (disc) stick.disc(iso + "Another name.iso", 50000, "ULUS-00001");
            else stick.eboot(eboots + "MINE", 50000, "SLUS00001");
            const Item lost = new_copy(stick, disc), wants = stick.game(2, 45000);
            stick.add({lost, wants});
            stick->queue.pause("1");
            stick.save();
            std::string text = stick.world.content(queueFile);
            const size_t at = text.find("\ngame\t1\t");
            CHECK(at != text.npos && stick.saved().size() == 1);
            if (at == text.npos) continue;
            if (damaged) text[at + 9] ^= 1;
            else text = without(text, "game");
            stick.world.put(queueFile, text);
            stick.world.files.space = rb::spareBytes + 5000;
            const Drive before = stick.drive();
            stick.world.start();
            const auto listed = [&] {
                rb::Stick now(stick.world.files);
                const std::atomic<bool> never = false;
                CHECK(now.scan({{}, "ms0:"}, never));
                const rb::RoomPlan plan = rb::plan_room(now.games(), {}, stick->queue.items(), {}, 0);
                // A disc is no PS1 game.
                return std::ranges::count_if(plan.rows, [&](const rb::RoomRow& row) { return disc || row.game.kind == OnStick::Eboot; });
            };
            CHECK(stick->queue.items().size() == 2 && listed() == 0);
            for (int i = 0; i < 3; ++i) stick->run();
            CHECK(stick->state("2") == State::NeedsAttention && stick->reason("2") == noSpace && stick.removed.empty() && stick.drive() == before);
            CHECK(stick.saved().size() == 1 && !stick.saved()[0].started);  // still ticked
            stick.world.start();
            CHECK(listed() == 0);
            // With the download it ends.
            stick->queue.remove("1");
            CHECK(listed() > 0);
            stick->queue.resume("2");
            stick->run();
            CHECK(stick->state("2") == State::Ready && !stick.removed.empty() && stick.removed[0].starts_with(disc ? iso + "Another" : eboots + "MINE"));
        }
}

TEST(the_game_of_a_download_in_the_file) {
    Stick stick(100000);
    for (const bool disc : {true, false}) {
        rb::Entries entries, read;
        entries.push_back(std::make_unique<rb::Entry>());
        entries[0]->item = new_copy(stick, disc);
        entries[0]->parts.resize(1);
        entries.push_back(std::make_unique<rb::Entry>());
        entries[1]->item = stick.game(2, 100);
        entries[1]->parts.resize(1);
        const std::string text = rb::to_text(entries, false);
        const std::string path = disc ? iso + "Other name.iso" : eboots + "OTHER";
        const rb::GameKey same{disc ? "ULUS00001" : "SLUS00001", "x"}, other{"ULUS00002", "y"};
        bool paused = false;
        CHECK(rb::from_text(text, read, paused) == rb::Loaded::All && read.size() == 2 && rb::to_text(read, false) == text);
        CHECK(rb::in_download(read[0]->item, path, same) && !rb::in_download(read[0]->item, path, other));
        CHECK(!rb::in_download(read[1]->item, path, same));
        // Without it, or with a damaged one, every game of its console can be this one. On the stick a PSP game's folder looks like a PS1
        // game's, but a disc is always a PSP game.
        const auto all_of_it = [&] {
            const Item& item = read.at(0)->item;
            return rb::in_download(item, path, same) && rb::in_download(item, path, other) && rb::in_download(item, eboots + "Cat/ANY", other) &&
                   rb::in_download(item, iso + "Any.cso", other) == disc && !rb::in_download(item, retro + "any.sfc", {"", "any"});
        };
        CHECK(rb::from_text(without(text, "game"), read, paused) == rb::Loaded::All && read.size() == 2 && all_of_it());
        for (size_t at = text.find("\ngame\t") + 1; text[at] != '\n'; ++at) {
            std::string damaged = text;
            damaged[at] ^= 1;
            CHECK(rb::from_text(damaged, read, paused) == rb::Loaded::SomeLost && read.size() == 2);
            CHECK(all_of_it());
        }
        // When the item itself is damaged, it isn't taken for the one before it.
        std::swap(entries[0], entries[1]);
        std::string damaged = rb::to_text(entries, false);
        damaged[damaged.find("item\t1\t") + 5] = '2';
        CHECK(rb::from_text(damaged, read, paused) == rb::Loaded::SomeLost && read.size() == 1 && !rb::in_download(read[0]->item, path, same));
        // A finished one doesn't need it.
        entries[1]->stage = rb::Stage::Placed;
        entries[1]->parts[0] = {.position = entries[1]->item.place.files[0].first.size, .checked = true};
        CHECK(rb::to_text(entries, false).find("\ngame\t") == text.npos);
    }
}

TEST_MAIN
