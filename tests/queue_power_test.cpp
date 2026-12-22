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
        // A second now and then, so the lease is renewed in between too.
        world.http.onChunk = [this](size_t sent) { world.clock += sent % 80 == 0; };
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

TEST_MAIN
