// What the log says about "Sort and filter": how long a list and the look for its games took, and never which games or filters.
#include "shelf.hpp"

namespace {

struct Told : Shelf {
    std::vector<std::pair<std::string, long long>> lines;
    explicit Told(int games = 60) : Shelf(games) {
        do_not_save();
        log = [this](const char* what, long long value) {
            if (has(what, "filter")) lines.emplace_back(what, value);
        };
        freeMemory = [] { return uint64_t{5000} * 1024; };
    }
    void pull() { files.losePowerAt = files.calls + 1; }
    // The value of the only line with this text, or -1.
    long long said(const std::string& text) const {
        long long value = -1;
        for (const auto& [what, number] : lines)
            if (what == text) value = value == -1 ? number : -2;
        return value;
    }
    size_t times(const std::string& part) const {
        return static_cast<size_t>(std::ranges::count_if(lines, [&](const auto& line) { return has(line.first, part); }));
    }
};

const std::string games = "filtered list, games:", filters = "filtered list, filters that are on:", made = "filtered list, made in ms:";
const std::string looked = "filter, games looked for on the drive:", took = "filter, that look took ms:", again = "filter, it began again, times:",
                  memory = "filter, free memory after it in KB:";
const std::string left = "filter, the look was given up, games looked for:", leftOut = "filter, the look was given up while the drive was out, games looked for:";

}  // namespace

TEST(a_list_without_a_filter_says_nothing) {
    Told psp;
    psp.begin();
    for (int i = 0; i < 60; ++i) psp.press(Key::Down);
    CHECK(psp.lines.empty());
}

TEST(a_filter_of_the_server) {
    Told psp;
    psp.begin().filter().set("Genre", "Puzzle").set("Favourites in RomM").show();
    CHECK(psp.lines.size() == 3 && psp.said(games) == 2 && psp.said(filters) == 2 && psp.said(made) >= 0);
    for (int i = 0; i < 5; ++i) psp.press(Key::Down);
    psp.pass(60);
    CHECK(psp.lines.size() == 3);
    for (const auto& [what, value] : psp.lines) CHECK(!has(what, "Puzzle") && !has(what, "A0") && !has(what, "PSP"));
}

TEST(the_look_for_games_that_are_here) {
    Told psp;
    psp.put_on_stick({2, 40});
    psp.begin().filter().set("On this PSP").show();
    CHECK(psp.lines.size() == 7 && psp.said(looked) == 60 && psp.said(took) >= 0 && psp.said(again) == 0 && psp.said(memory) == 5000);
    CHECK(psp.said(games) == 2 && psp.said(filters) == 1 && psp.said(made) >= 0);
    psp.pass(60);
    CHECK(psp.lines.size() == 7);
    // All is known by now, so only the list is new.
    psp.lines.clear();
    psp.filter().set("On this PSP").show();
    CHECK(psp.lines.size() == 3 && psp.said(games) == 58);
}

TEST(the_drive_is_out_during_the_look) {
    Told psp;
    psp.put_on_stick({2});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return has(psp.view().bar, "Looked at 25"); });
    psp.pull();
    psp.settle();
    psp.pass(60);
    CHECK(psp.lines.empty());
    psp.files.restart();
    psp.pass(12);
    CHECK(psp.said(looked) == 85 && psp.said(again) == 1 && psp.said(games) == 1 && psp.lines.size() == 7);
}

TEST(the_list_is_left_during_the_look) {
    for (const bool out : {false, true}) {
        Told psp;
        psp.put_on_stick({2});
        psp.begin().filter().set("On this PSP");
        psp.app->key(Key::Back);
        psp.work_until([&] { return has(psp.view().bar, "Looked at 25"); });
        if (out) psp.pull();
        if (out) psp.settle();
        psp.app->key(Key::Back);
        psp.app->key(Key::Back);
        CHECK(psp.lines.size() == 1 && psp.said(out ? leftOut : left) == 25);
    }
}

TEST(the_app_ends_during_the_look) {
    Told psp;
    psp.put_on_stick({2});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return has(psp.view().bar, "Looked at 25"); });
    psp.app->stop();
    CHECK(psp.lines.size() == 1 && psp.said(left) == 25);
}

TEST(the_server_stops_answering_during_the_look) {
    Told psp;
    psp.put_on_stick({2});
    psp.begin().filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return has(psp.view().bar, "Looked at 25"); });
    psp.site.nets[origin] = rb::Net::Offline;
    psp.settle();
    psp.site.nets.clear();
    psp.pass(60);
    CHECK(psp.said(looked) == 60 && psp.said(again) >= 1);
}

// One download or a few changed games aren't worth lines.
TEST(a_small_look_later_says_nothing) {
    Told psp;
    psp.begin().filter().set("On this PSP").set("On this PSP").show();
    CHECK(psp.said(looked) == 60 && psp.said(games) == 60);
    psp.lines.clear();
    psp.press({Key::Ok, Key::Ok}).download();
    psp.pass(20);
    CHECK(psp.times("filter") == 0);
}

TEST_MAIN
