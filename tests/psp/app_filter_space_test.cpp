// "Fits in the free space" while downloads wait, run and stop.
#include "shelf.hpp"

namespace {

// The sizes are 1000 KB, 2000 KB and so on.
struct Sizes : Shelf {
    explicit Sizes(uint64_t kb) {
        for (int i = 0; i < 60; ++i) site.games.at(static_cast<size_t>(i)).files.at(0).size = static_cast<uint64_t>(i + 1) * 1000 * KB;
        serve();
        downloads.chunk = 100 * KB;
        begin();
        files.space = rb::spareBytes + kb * KB;
        filter().set("Fits in the free space").show();
    }
    static constexpr uint64_t KB = 1024;
    // Back to the list from the page of Downloads.
    Sizes& back() {
        for (int i = 0; i < 4 && view().kind != Kind::Library; ++i) press(Key::Back);
        CHECK(view().kind == Kind::Library);
        return *this;
    }
    Sizes& queue(const std::string& game) {
        to_game(game).press({Key::Ok, Key::Ok});
        return back();
    }
};

}  // namespace

TEST(a_queued_game_does_not_count_against_itself) {
    Sizes psp(5500);
    CHECK(psp.view().detail == "Fits: 5 games");
    psp.serve_as(psp.site.games.at(3), bytes(4000 * Sizes::KB, 4));
    psp.queue("A003");
    CHECK((psp.names() == Strings{"A000", "A003"}));
    // Now it doesn't fit itself.
    psp.files.space = rb::spareBytes + 3500 * Sizes::KB;
    psp.pass(12);
    CHECK(psp.view().total == 0 && has(psp.view().message, noMatch));
}

// It needs only what is still missing.
TEST(a_part_that_is_here) {
    Sizes psp(5500);
    psp.serve_as(psp.site.games.at(3), bytes(4000 * Sizes::KB, 4));
    psp.queue("A003");
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent >= 3000 * Sizes::KB) psp.app->hold("The battery is low.");
    };
    psp.app->work(Worker::Downloads);
    psp.app->hold("");
    psp.downloads.onChunk = nullptr;
    psp.files.space = rb::spareBytes + 1500 * Sizes::KB;
    psp.pass(12);
    CHECK(psp.view().detail == "Fits: 1 game" && psp.names() == Strings{"A003"});
}

// Between two readings of the free space, the queue's need gets smaller each second.
TEST(the_room_does_not_grow_during_a_download) {
    Sizes psp(5500);
    psp.serve_as(psp.site.games.at(3), bytes(4000 * Sizes::KB, 4));
    psp.queue("A003");
    std::set<std::string> told;
    psp.downloads.onChunk = [&](size_t) {
        ++psp.clock;
        psp.app->tick();
        while (psp.app->work(Worker::Jobs)) {}
        psp.app->tick();
        told.insert(psp.view().detail);
    };
    psp.app->work(Worker::Downloads);
    CHECK(told == std::set<std::string>{"Fits: 2 games"});
    psp.downloads.onChunk = nullptr;
    psp.pass(12);
    CHECK(psp.view().detail == "Fits: 1 game");
}

TEST(the_free_space_can_not_be_read) {
    Shelf psp;
    psp.begin().filter().set("On this PSP").set("On this PSP").show();
    CHECK(psp.view().total == 60);
    psp.files.noDrives = {"ms0:"};
    psp.site.nets[origin] = rb::Net::Offline;
    psp.filter().set("Fits in the free space").show();
    CHECK(psp.view().total == 0 && psp.view().message == "The free space can't be read now." && psp.ok() == "Clear filters");
    psp.files.noDrives.clear();
    psp.site.nets.clear();
    psp.pass(12);
    CHECK(psp.view().detail == "Not on this PSP, Fits: 60 games" && psp.view().message.empty());
    // One reading that fails takes nothing away.
    psp.files.noDrives = {"ms0:"};
    psp.pass(12);
    CHECK(psp.view().total == 60);
}

TEST_MAIN
