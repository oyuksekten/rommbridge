// Which connection the app joins, on a made-up PSP with the real files.
#include "choice.hpp"

#include "../test_disk.hpp"
#include "check.hpp"
#include "files_psp.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

const std::string path = "ms0:/PSP/GAME/ROMMBRIDGE/data/wifi.txt";

struct Console {
    TestDisk disk;
    std::unique_ptr<PspFiles> files;
    std::vector<Connection> saved = {{1, "Home", "one"}, {3, "Home", "two"}, {4, "Phone", ""}};
    Connection joined;
    std::vector<std::string> log;
    bool logging = true;
    std::unique_ptr<Choice> choice;

    Console() { start(); }
    void start() {
        choice = nullptr;
        files = std::make_unique<PspFiles>();
        log.clear();
        choice = std::make_unique<Choice>(*files, path,
                                          Choice::Console{[this] { return saved; }, [this] { return joined; },
                                                          [this](const char* what, long long) { if (logging) log.push_back(what); }});
        choice->find();
    }
    void close(bool joinedOne) {
        choice->choose(joinedOne);
        choice->save();
    }
    void join(std::string name, std::string network) {
        joined = {0, std::move(name), std::move(network)};
        close(true);
    }
    bool failed() const {
        return std::ranges::any_of(log, [](const std::string& line) { return line.starts_with("FAIL"); });
    }
    std::string file() const { return disk.has(path) ? disk.content(path) : "none"; }
};

}  // namespace

TEST(nothing_is_chosen_at_first) {
    Console psp;
    CHECK(psp.choice->id() == 0 && psp.choice->network().empty() && psp.file() == "none" && !psp.failed());
}

TEST(the_choice_is_there_at_the_next_start) {
    Console psp;
    psp.join("Home", "two");
    CHECK(psp.choice->id() == 3 && psp.choice->network() == "two" && psp.file() == "3\n" && !psp.failed());
    psp.start();
    CHECK(psp.choice->id() == 3 && psp.choice->network() == "two");
    psp.join("Phone", "");
    psp.start();
    CHECK(psp.choice->id() == 4 && psp.choice->network() == "Phone");  // it has only the name that the player gave it
}

TEST(the_same_choice_is_not_written_again) {
    Console psp;
    psp.join("Home", "two");
    const int calls = psp.disk.calls;
    psp.join("Home", "two");
    CHECK(psp.disk.calls == calls && psp.choice->id() == 3);
}

TEST(one_that_was_deleted_on_the_psp) {
    Console psp;
    psp.join("Home", "two");
    std::erase_if(psp.saved, [](const Connection& one) { return one.id == 3; });
    // In the window itself, which then closed without another one.
    psp.close(false);
    CHECK(psp.choice->id() == 0 && psp.choice->network().empty());
    // Or in the PSP's menu, before the start.
    psp.start();
    CHECK(psp.choice->id() == 0 && psp.choice->network().empty() && !psp.failed());
    psp.join("Home", "one");
    psp.start();
    CHECK(psp.choice->id() == 1);
}

TEST(the_window_was_cancelled) {
    Console psp;
    psp.close(false);
    CHECK(psp.choice->id() == 0 && psp.file() == "none");
    psp.join("Home", "one");
    psp.joined = {0, "Phone", ""};  // what the PSP still says doesn't count
    psp.close(false);
    CHECK(psp.choice->id() == 1 && psp.file() == "1\n");
}

// Two with one name and no network name, or one that the player didn't save: the choice from before stays.
TEST(it_is_not_clear_which_one_was_joined) {
    Console psp;
    psp.join("Home", "");
    CHECK(psp.choice->id() == 0 && psp.file() == "none" && psp.log.size() == 2 && !psp.failed());
    psp.join("Phone", "");
    psp.join("Home", "");
    CHECK(psp.choice->id() == 4 && psp.choice->network() == "Phone" && psp.file() == "4\n");
    psp.join("Other", "one");
    CHECK(psp.choice->id() == 4 && psp.file() == "4\n");
}

TEST(a_choice_that_can_not_be_saved_counts_until_the_end) {
    Console psp;
    psp.disk.eject();
    psp.join("Home", "two");
    CHECK(psp.choice->id() == 3 && psp.choice->network() == "two" && psp.failed());
    psp.disk.insert();
    CHECK(psp.file() == "none");
    // Chosen once more, it is saved.
    psp.join("Home", "two");
    CHECK(psp.file() == "3\n");
}

// Main tells Joiner of the choice between the two, so that Wi-Fi is joined again also when there is no memory for the save.
TEST(the_choice_counts_without_memory_for_the_save) {
    int failures = 0;
    bool failed = true;
    for (int works = 0; failed && works < 1000; ++works) {
        Console psp;
        psp.join("Home", "one");
        psp.joined = {0, "Home", "two"};
        psp.log.reserve(10);
        psp.choice->choose(true);
        CHECK(psp.choice->id() == 3 && psp.choice->network() == "two" && psp.file() == "1\n");
        Joiner joiner;
        joiner.window_closed(true);
        joiner.chosen(psp.choice->id() != 0);
        psp.logging = false;
        {
            const ShortMemory shortMemory(works);
            psp.choice->save();
        }
        failed = ShortMemory::failed();
        psp.logging = true;
        failures += psp.file() != "3\n";
        CHECK(psp.choice->id() == 3 && (failed || psp.file() == "3\n"));
        // Wi-Fi drops.
        CHECK(joiner.step(1000, {}, true) == Joiner::Do::Leave && joiner.step(1100, {}, true) == Joiner::Do::Join);
        psp.choice->save();  // with memory, and the player chose it once more
        psp.start();
        CHECK(psp.choice->id() == 3 && psp.file() == "3\n" && !psp.failed());
    }
    CHECK(!failed && failures > 0);
}

// The power can go at any call of a save. The next start has the old choice or the new one.
TEST(a_save_that_was_interrupted) {
    int both[2] = {};
    bool finished = false;
    for (int at = 1; !finished; ++at) {
        Console psp;
        psp.join("Home", "one");
        psp.disk.losePowerAt = psp.disk.calls + at;
        psp.join("Home", "two");
        finished = psp.disk.powered();
        psp.disk.restart();
        psp.start();
        const int id = psp.choice->id();
        CHECK((id == 1 || id == 3) && !psp.failed() && (!finished || id == 3));
        ++both[id == 3];
        // The new one can be complete beside the old one's place.
        Console other;
        other.disk.put(path + ".new", "4\n");
        other.start();
        CHECK(other.choice->id() == 4 && other.file() == "4\n");
    }
    CHECK(both[0] > 0 && both[1] > 1);
}

TEST(a_file_with_something_else) {
    for (const char* text : {"", "0\n", "11\n", "x", "3 is the connection of before\n"}) {
        Console psp;
        psp.disk.put(path, text);
        psp.start();
        CHECK(psp.choice->id() == 0 && !psp.failed());
    }
}

TEST_MAIN
