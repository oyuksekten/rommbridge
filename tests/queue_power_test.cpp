// Loses power at every single file call and looks at the disk before each call and after each loss.
#include "queue_tools.hpp"

namespace {

const std::string cueText = "FILE \"a.bin\" BINARY\n  TRACK 01 MODE2/2352\n";
const std::vector<std::string> names = {"a.bin", "a.cue"};

// What a power loss leaves of the change being made and of the bytes that weren't flushed.
struct Loss {
    bool done;
    uint64_t kept;
    bool vanish;
};
std::vector<Loss> all_losses() {
    std::vector<Loss> losses;
    for (const bool done : {false, true})
        for (const uint64_t kept : {0ull, 17ull, ~0ull})
            for (const bool vanish : {false, true}) losses.push_back({done, kept, vanish});
    return losses;
}

struct Disc {
    World world;
    const bool replace;
    Item item;
    bool good = true;

    explicit Disc(bool replacing) : replace(replacing), item(game(world.http, 1, {{"a.bin", bytes(330, 1)}, {"a.cue", cueText}})) {
        item.replace = replace;
        if (replace)
            for (const std::string& name : names) world.put(roms + name, "the old " + name);
        // Some seconds now and then, so the lease is renewed in between too.
        world.http.onChunk = [this](size_t sent) { world.clock += sent % 80 == 0 ? 3 : 0; };
        world.files.before = [this](std::string_view, const std::string&) { look(); };
    }

    void look() {
        int whole = 0, old = 0;
        for (size_t i = 0; i < names.size(); ++i) {
            const std::string path = roms + names[i], &wanted = world.http.served.at(address(item, i)).content;
            const std::string now = world.content(path), before = "the old " + names[i];
            const bool isNew = now == wanted, isOld = replace && now == before;
            if (world.has(path) && !isNew && !isOld) fail("a wrong file has the final name", path);
            whole += isNew;
            old += isOld || (replace && world.content(path + ".old") == before);
        }
        if (whole > 0 && !replace && world.content(roms + "a.cue") != "nothing there" && whole < 2)
            fail("a .cue without its track", roms);
        // Every old file can be recovered until every new one is there.
        if (replace && whole < 2 && old < 2) fail("an old file is gone", roms);
        const bool newCue = world.content(roms + "a.cue") == cueText;
        if (newCue && whole < 2) fail("the .cue came before its track", roms);
    }

    void power_loss(int at, const Loss& loss) {
        world.files.losePowerAt = at;
        world.files.lastCallDone = loss.done;
        world.files.unflushedKept = loss.kept;
        world.files.newFilesVanish = loss.vanish;
    }

    // Switches the console on again.
    void restart() {
        world.files.restart();
        look();
        world.start();
        // Whatever is recorded is on the disk.
        const Item found = world->item("1");
        uint64_t onDisk = 0;
        for (const std::string& name : names) {
            if (world.has(roms + name + ".part")) onDisk += world.content(roms + name + ".part").size();
            else if (world.has(roms + name)) onDisk += world.content(roms + name).size();
        }
        if (found.done > onDisk) fail("the record is ahead of the disk", queueFile);
        if (found.state == State::Ready && !finals_done()) fail("ready too early", queueFile);
    }

    // As the player would, also when the power went before it was saved.
    void add() {
        if (world->queue.items().empty()) world->queue.add({item});
    }
    void run_until_ready() {
        add();
        for (int i = 0; i < 3 && !world->all_ready(); ++i) world->run();
        world->run();
    }
    bool finals_done() const {
        return world.content(roms + "a.bin") == bytes(330, 1) && world.content(roms + "a.cue") == cueText;
    }
    bool finished() {
        if (!world->all_ready()) std::printf("  %s\n", world->reason("1").c_str());
        return good && world->all_ready() && world.complete(item);
    }

    void fail(const char* what, const std::string& path) {
        if (good) std::printf("  %s: %s\n", what, path.c_str());
        good = false;
    }
};

int calls_in_one_go(bool replace) {
    Disc disc(replace);
    disc.add();
    disc.world->run();
    CHECK(disc.finished());
    return disc.world.files.calls;
}

void lose_power_at_each_call(bool replace) {
    const int calls = calls_in_one_go(replace);
    CHECK(calls > 70);
    for (const Loss& loss : all_losses()) {
        for (int at = 2; at <= calls; ++at) {  // the first call was in the constructor
            Disc disc(replace);
            disc.add();
            disc.power_loss(at, loss);
            disc.world->run();
            disc.restart();
            disc.run_until_ready();
            if (disc.finished()) continue;
            std::printf("  call %d of %d, done %d, kept %llu, vanish %d\n", at, calls, loss.done,
                        static_cast<unsigned long long>(loss.kept), loss.vanish);
            CHECK(false);
            return;
        }
    }
}

// The second loss comes while the first one is being repaired.
void lose_power_twice(bool replace) {
    const int calls = calls_in_one_go(replace);
    for (const Loss& loss : all_losses()) {
        for (int first = 2; first <= calls; first += 7) {
            for (int second = 1 + first % 4; second <= 60; second += 5) {
                Disc disc(replace);
                disc.add();
                disc.power_loss(first, loss);
                disc.world->run();
                disc.restart();
                disc.add();
                disc.power_loss(disc.world.files.calls + second, loss);
                disc.world->run();
                disc.restart();
                disc.run_until_ready();
                if (disc.finished()) continue;
                std::printf("  calls %d and %d\n", first, second);
                CHECK(false);
                return;
            }
        }
    }
}

}  // namespace

TEST(power_loss_everywhere) { lose_power_at_each_call(false); }
TEST(replace_power_loss) { lose_power_at_each_call(true); }
TEST(second_power_loss) { lose_power_twice(false); }
TEST(second_power_loss_while_replacing) { lose_power_twice(true); }

TEST(removed_after_a_power_loss) {
    // The player gives up: the old game is whole again, or the new one if it was finished.
    const int calls = calls_in_one_go(true);
    for (const Loss& loss : all_losses()) {
        for (int at = 2; at <= calls; ++at) {  // the first call was in the constructor
            Disc disc(true);
            disc.add();
            disc.power_loss(at, loss);
            disc.world->run();
            disc.restart();
            const bool finished = disc.finals_done();
            disc.world->queue.remove("1");
            // The power goes once more while the item is being removed.
            disc.power_loss(disc.world.files.calls + 1 + at % 40, loss);
            disc.world->run();
            disc.restart();
            disc.world->queue.remove("1");
            disc.world->run();
            disc.world->run();
            const bool old = disc.world.content(roms + "a.bin") == "the old a.bin" &&
                             disc.world.content(roms + "a.cue") == "the old a.cue";
            const bool clean = !disc.world.has(roms + "a.bin.part") && !disc.world.has(roms + "a.cue.part") &&
                               !disc.world.has(roms + "a.bin.old") && !disc.world.has(roms + "a.cue.old");
            if (disc.good && (old || (finished && disc.finals_done())) && clean) continue;
            std::printf("  call %d of %d\n", at, calls);
            CHECK(false);
            return;
        }
    }
}

// ---- One failed call, with the power on

namespace {

struct Flow {
    const char* name;
    const char* loss;  // before the flow, the power goes at the call with this name...
    int lossCount;     // ...the time it comes for the lossCount-th time; 0: never
    int failRename;    // this rename of the flow fails too; 0: none
    bool remove;       // the player removes the item
};

// Every .part and .old belongs to an item in queue.tsv.
void check_records(Disc& disc) {
    for (const auto& [path, file] : disc.world.files.files)
        if ((path.ends_with(".part") || path.ends_with(".old")) &&
            disc.world.content(queueFile).find("item\t1\t") == std::string::npos)
            disc.fail("a file without a record", path);
}

// Prepares the disc, then lets one call of the flow fail. Returns how many calls the flow made.
int run_flow(const Flow& flow, int failing, bool& good) {
    Disc disc(true);
    disc.add();
    int renames = 0, count = 0;
    if (flow.lossCount > 0) {
        disc.world.files.before = [&](std::string_view call, const std::string&) {
            if (call == flow.loss && ++count == flow.lossCount) disc.world.files.losePowerAt = disc.world.files.calls + 1;
        };
        disc.world->run();
        disc.restart();
        CHECK(count >= flow.lossCount);
    }
    const bool finished = disc.finals_done();
    const int start = disc.world.files.calls;
    disc.world.files.before = [&](std::string_view call, const std::string&) {
        disc.look();
        const bool rename = call == "rename" && ++renames == flow.failRename;
        if (rename || disc.world.files.calls + 1 == start + failing) disc.world.files.failAt = disc.world.files.calls + 1;
    };
    if (flow.remove) disc.world->queue.remove("1");
    disc.world->run();
    check_records(disc);
    const int calls = disc.world.files.calls - start;
    for (int i = 0; i < 4; ++i) {
        disc.world->queue.resume("1");
        if (i == 1) disc.world.start();  // the app starts again
        disc.world->run();
        check_records(disc);
    }
    if (flow.remove) {
        const bool old = disc.world.content(roms + "a.bin") == "the old a.bin" &&
                         disc.world.content(roms + "a.cue") == "the old a.cue";
        good = disc.good && (old || finished) && disc.world->queue.items().empty();
        for (const auto& [path, file] : disc.world.files.files)
            good = good && !path.ends_with(".part") && !path.ends_with(".old");
    } else {
        good = disc.finished();
    }
    return calls;
}

}  // namespace

TEST(one_failed_call_in_every_flow) {
    std::vector<Flow> flows = {{"replace", "", 0, 0, false}, {"remove at once", "", 0, 0, true}};
    for (int rename = 1; rename <= 4; ++rename) flows.push_back({"put back", "", 0, rename, false});
    // While downloading, while renaming, and while deleting the old files.
    const std::pair<const char*, int> losses[] = {{"append", 5}, {"append", 10}, {"rename", 1}, {"rename", 2},
                                                  {"rename", 3}, {"rename", 4},  {"remove", 1}, {"remove", 2}};
    for (const auto& [loss, count] : losses) {
        for (const bool remove : {false, true}) {
            flows.push_back({"after a power loss", loss, count, 0, remove});
            flows.push_back({"after a power loss, with a failed rename", loss, count, 1, remove});
        }
    }
    for (const Flow& flow : flows) {
        bool good = false;
        const int calls = run_flow(flow, 0, good);
        CHECK(good);
        // Some more: a failed call makes the flow longer.
        for (int failing = 1; failing <= calls + 10; ++failing) {
            run_flow(flow, failing, good);
            if (good) continue;
            std::printf("  %s (%s %d, rename %d fails, removed %d): call %d of %d\n", flow.name, flow.loss,
                        flow.lossCount, flow.failRename, flow.remove, failing, calls);
            CHECK(false);
            break;
        }
    }
}

TEST(removed_while_a_new_file_cannot_be_looked_at) {
    // The new .bin has its name and the .cue hasn't. The player removes the item, and one look at the .bin fails.
    Disc disc(true);
    disc.add();
    int renames = 0;
    disc.world.files.before = [&](std::string_view call, const std::string&) {
        if (call == "rename" && ++renames == 4) disc.world.files.losePowerAt = disc.world.files.calls + 1;
    };
    disc.world->run();
    disc.restart();
    CHECK(disc.world.content(roms + "a.bin") == bytes(330, 1) && !disc.world.has(roms + "a.cue"));
    bool failed = false;
    disc.world.files.before = [&](std::string_view call, const std::string& path) {
        if (failed || call != "size" || path != roms + "a.bin") return;
        failed = true;
        disc.world.files.failAt = disc.world.files.calls + 1;
    };
    disc.world->queue.remove("1");
    disc.world->run();
    CHECK(failed && disc.world.content(roms + "a.bin.old") == "the old a.bin");
    CHECK(!disc.world.has(roms + "a.cue") && disc.world->queue.items().empty());
    disc.world->run();
    CHECK(disc.world.content(roms + "a.bin") == "the old a.bin" && disc.world.content(roms + "a.cue") == "the old a.cue");
    CHECK(!disc.world.has(roms + "a.bin.old") && !disc.world.has(roms + "a.bin.part"));
}

// ---- Licences

namespace {

struct Store {
    World world;
    Item item;
    bool foreign = false;  // somebody else's licence has come
    bool good = true;

    // appearAt: the call before which it comes, if ours isn't there yet. 0: never.
    explicit Store(int appearAt, bool licenceOnly = false) : item(store_game(world.http)) {
        if (licenceOnly) item = only_licence(item);
        world.files.before = [this, appearAt](std::string_view, const std::string&) {
            if (world.files.calls + 1 == appearAt && !world.has(licencePath)) {
                world.put(licencePath, foreignKey);
                foreign = true;
            }
            look();
        };
    }
    void look() {
        const bool right = foreign ? world.content(licencePath) == foreignKey
                                   : !world.has(licencePath) || world.content(licencePath) == licenceKey;
        if (good && !right) std::printf("  the licence is wrong: %s\n", world.content(licencePath).c_str());
        good = good && right;
    }
    void add() {
        if (world->queue.items().empty()) world->queue.add({item});
    }
    void lose_power(int at, const Loss& loss) {
        world.files.losePowerAt = at;
        world.files.lastCallDone = loss.done;
        world.files.unflushedKept = loss.kept;
        world.files.newFilesVanish = loss.vanish;
        world->run();
        world.files.restart();
        look();
        world.start();
    }
    bool clean() const {
        return std::ranges::none_of(world.files.files, [](const auto& file) {
            return file.first.ends_with(".part") || file.first.ends_with(".old");
        });
    }
    bool finished() {
        look();
        return good && clean() && world->all_ready() && world.has(licencePath) &&
               (is_licence_only(item) || world.content("/dev_hdd0/packages/game1.pkg") == bytes(300, 1));
    }
};

int calls_for_store(bool licenceOnly) {
    Store store(0, licenceOnly);
    store.add();
    store.world->run();
    CHECK(store.finished());
    return store.world.files.calls;
}

}  // namespace

TEST(licence_power_loss_everywhere) {
    for (const bool licenceOnly : {false, true}) {
        const int calls = calls_for_store(licenceOnly);
        for (const Loss& loss : all_losses()) {
            for (int at = 2; at <= calls; ++at) {
                for (const bool remove : {false, true}) {
                    Store store(0, licenceOnly);
                    store.add();
                    store.lose_power(at, loss);
                    if (remove) store.world->queue.remove(store.item.id);
                    else store.add();
                    for (int i = 0; i < 3; ++i) store.world->run();
                    if (remove ? store.good && store.clean() && store.world->queue.items().empty() : store.finished()) continue;
                    std::printf("  call %d of %d, removed %d\n", at, calls, remove);
                    CHECK(false);
                    return;
                }
            }
        }
    }
}

TEST(foreign_licence_and_a_power_loss) {
    // It comes at each call, and the power goes soon after.
    const auto works = [](bool licenceOnly, int appear, int at, const Loss& loss, bool remove) {
        Store store(appear, licenceOnly);
        store.add();
        store.lose_power(at, loss);
        if (remove) store.world->queue.remove(store.item.id);
        else store.add();
        for (int i = 0; i < 3; ++i) store.world->run();
        return remove ? store.good && store.clean() && store.world->queue.items().empty() : store.finished();
    };
    for (const bool licenceOnly : {false, true}) {
        const int calls = calls_for_store(licenceOnly);
        for (const Loss& loss : {Loss{false, 0, true}, Loss{true, ~0ull, false}}) {
            for (int appear = 2; appear <= calls; ++appear) {
                for (int at = appear; at < appear + 14; ++at) {
                    for (const bool remove : {false, true}) {
                        if (works(licenceOnly, appear, at, loss, remove)) continue;
                        std::printf("  only the licence %d: comes at %d of %d, power goes at %d, removed %d\n", licenceOnly,
                                    appear, calls, at, remove);
                        CHECK(false);
                        return;
                    }
                }
            }
        }
    }
}

TEST(foreign_licence_and_a_failed_call) {
    const int calls = calls_for_store(false);
    for (int appear = 2; appear <= calls; ++appear) {
        for (int at = appear; at < appear + 14; ++at) {
            Store store(appear);
            store.add();
            store.world.files.failAt = at;
            store.world->run();
            for (int i = 0; i < 4; ++i) {
                store.world->queue.resume("1");
                store.world->run();
            }
            if (store.finished()) continue;
            std::printf("  comes at %d of %d, call %d fails: %s\n", appear, calls, at, store.world->reason("1").c_str());
            CHECK(false);
            return;
        }
    }
}

TEST_MAIN
