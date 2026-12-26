// Settings > "Lists and covers" and its two pages: their rows, values, hints and messages in each state.
#include "../check.hpp"
#include "../../core/source/covers_page.hpp"

using rb::CoversChoice;
using rb::CoversNow;
using rb::CoversPage;
using rb::Key;
using rb::Row;
using rb::SavedNow;
using Of = CoversPage::Of;
using Stage = rb::AllCovers::Stage;

namespace {

constexpr uint64_t MB = 1 << 20;
const std::string leave = ". You can leave this page.";

struct Shown {
    std::vector<CoversChoice> chosen;
    CoversPage page;
    explicit Shown(Of of, const CoversNow& now = {}, const char* drive = "ms0:")
        : page(of, drive, [this](CoversChoice choice) { chosen.push_back(choice); }) {
        page.update(now);
    }
    const Row& row(size_t i) const { return page.page().rows.at(i); }
    const std::string& message() const { return page.page().message; }
    // What X does on this row, or nothing.
    std::string hint(int row) {
        page.move(-10);
        page.move(row);
        const auto keys = page.keys();
        return keys.empty() ? "" : keys.front().second;
    }
};
// One of the two, and the other at rest.
CoversNow only(bool lists, const SavedNow& one) { return lists ? CoversNow{one, {}} : CoversNow{{}, one}; }
SavedNow loads(std::optional<uint64_t> time = {}) {
    return {.all = Stage::Loading, .left = 4284, .total = 5524, .percent = 22, .time = time, .used = MB};
}
SavedNow comes_next() { return {.all = Stage::Loading, .left = 5524, .total = 5524, .after = true, .used = 0}; }

}  // namespace

TEST(the_rows) {
    const auto texts = [](const Shown& shown) {
        std::vector<std::string> all;
        for (const Row& row : shown.page.page().rows) all.push_back(row.text);
        return all;
    };
    const Shown both(Of::Both), lists(Of::Lists), covers(Of::Covers);
    CHECK(both.page.page().title == "Lists and covers" && both.page.page().detail == "Settings");
    CHECK(texts(both) == (std::vector<std::string>{"Game lists", "Covers", "Download both"}));
    CHECK(lists.page.page().title == "Game lists" && lists.page.page().detail == "Lists and covers");
    CHECK(texts(lists) == (std::vector<std::string>{"Download all", "Save while browsing", "Delete saved game lists"}));
    CHECK(covers.page.page().title == "Covers" && covers.page.page().detail == "Lists and covers");
    CHECK(texts(covers) == (std::vector<std::string>{"Download all", "Save while browsing", "Delete saved covers"}));
}

TEST(only_rows_that_open_a_page_have_the_arrow) {
    for (const SavedNow& now : {SavedNow{}, loads(720), comes_next(), SavedNow{.all = Stage::NoServer}}) {
        const Shown both(Of::Both, {now, now});
        CHECK(both.row(0).opens && both.row(1).opens && !both.row(2).opens);
        for (const Of of : {Of::Lists, Of::Covers}) {
            const Shown part(of, {now, now});
            for (size_t i = 0; i < 3; ++i) CHECK(!part.row(i).opens);
        }
    }
}

TEST(what_x_chooses) {
    using enum CoversChoice;
    const auto chosen = [](Of of) {
        Shown shown(of, {{.used = MB}, {.used = MB}});
        for (int i = 0; i < 3; ++i) {
            shown.hint(i);
            CHECK(!shown.page.press(Key::Select));
            if (const auto action = shown.page.press(Key::Ok)) action();
        }
        return shown.chosen;
    };
    CHECK(chosen(Of::Both) == (std::vector{OpenLists, OpenCovers, AllOfBoth}));
    CHECK(chosen(Of::Lists) == (std::vector{AllLists, SaveLists, DeleteLists}));
    CHECK(chosen(Of::Covers) == (std::vector{AllCovers, SaveCovers, DeleteCovers}));
}

TEST(at_rest) {
    Shown both(Of::Both, {{.used = 0}, {.used = 97 * MB}});
    CHECK(both.row(0).detail == "None saved" && both.row(1).detail == "97 MB saved" && both.row(2).detail.empty());
    CHECK(both.message() == "Saved lists and covers show at once, without a download." && !both.page.warns());
    CHECK(both.hint(0) == "Open" && both.hint(1) == "Open" && both.hint(2) == "Download");
    both.page.update({});  // not counted yet
    CHECK(both.row(0).detail.empty() && both.row(1).detail.empty());
    for (const bool lists : {true, false}) {
        Shown part(lists ? Of::Lists : Of::Covers, only(lists, {.used = 97 * MB}));
        CHECK(part.row(0).detail.empty() && part.row(1).detail == "On" && part.row(2).detail == "97 MB");
        CHECK(part.message() == (lists ? "Saved lists show at once, also when the server doesn't answer." : "Saved covers show at once and aren't downloaded again."));
        CHECK(part.hint(0) == "Download" && part.hint(1) == "Change" && part.hint(2) == "Delete" && !part.page.warns());
        part.page.update(only(lists, {.save = false, .used = 0}));
        CHECK(part.row(1).detail == "Off" && part.row(2).detail == "None" && part.hint(0) == "Download" && part.hint(2).empty());
    }
}

TEST(each_state) {
    const std::vector<std::tuple<SavedNow, std::string, std::string, std::string>> states = {
        // on the part's own page, on the first one, and what X does on "Download all"
        {{.all = Stage::Counting, .used = MB}, "Counting", "Counting", "Stop"},
        {{.all = Stage::Loading, .total = 5524, .percent = 99, .used = MB}, "Checking", "Checking", "Stop"},
        {comes_next(), "Comes next", "Comes next", "Stop"},
        {{.all = Stage::Done, .used = 97 * MB}, "Done", "97 MB saved", "Download"},
        {{.all = Stage::Done}, "Done", "Done", "Download"},
        {{.nowhere = true, .used = MB}, "Stopped", "Stopped", "Cancel"},
    };
    for (const bool lists : {true, false}) {
        const Of of = lists ? Of::Lists : Of::Covers;
        for (const bool save : {true, false}) {
            for (auto [now, own, first, hint] : states) {
                now.save = save;
                Shown part(of, only(lists, now)), both(Of::Both, only(lists, now));
                CHECK(part.row(0).detail == own && part.row(0).percent == -1 && part.hint(0) == hint);
                CHECK(both.row(lists ? 0 : 1).detail == first && both.row(lists ? 0 : 1).percent == -1 && both.hint(lists ? 0 : 1) == "Open");
                CHECK(both.row(lists ? 1 : 0).detail.empty() && both.hint(2) == "Download");
            }
            SavedNow now = loads();
            now.save = save;
            const std::string text = lists ? "1,240 of 5,524 games, 22%" : "1,240 of 5,524 covers, 22%";
            Shown part(of, only(lists, now)), both(Of::Both, only(lists, now));
            CHECK(part.row(0).detail == text && part.row(0).percent == 22 && part.hint(0) == "Stop");
            CHECK(both.row(lists ? 0 : 1).detail == text && both.row(lists ? 0 : 1).percent == 22);
            for (const Stage stage : {Stage::NoServer, Stage::NoSaving, Stage::NoRoom, Stage::NoOrders}) {
                now.all = stage;
                part.page.update(only(lists, now));
                both.page.update(only(lists, now));
                const std::string left = lists ? "Stopped, 4,284 games left" : "Stopped, 4,284 covers left";
                CHECK(part.row(0).detail == left && part.row(0).percent == -1 && both.row(lists ? 0 : 1).detail == left && part.hint(0) == "Download");
                CHECK(part.page.warns() && both.page.warns() && !part.message().empty() && part.message() == both.message());
            }
        }
    }
}

TEST(download_both_stops_only_when_both_go) {
    CHECK(Shown(Of::Both, {loads(), comes_next()}).hint(2) == "Stop");
    CHECK(Shown(Of::Both, {loads(), {}}).hint(2) == "Download" && Shown(Of::Both, {{}, loads()}).hint(2) == "Download");
}

TEST(what_goes_on_is_said) {
    for (const bool lists : {true, false}) {
        const std::string name = lists ? "the game lists" : "the covers", other = lists ? "the covers" : "the game lists";
        const auto messages = [&](const SavedNow& one, const SavedNow& second = {}) {
            const CoversNow now = lists ? CoversNow{one, second} : CoversNow{second, one};
            const Shown both(Of::Both, now), part(lists ? Of::Lists : Of::Covers, now);
            CHECK(!both.page.warns() && !part.page.warns() && both.message() == part.message());
            return part.message();
        };
        CHECK(messages(loads()) == "Working out the time left" + leave);
        CHECK(messages(loads(720)) == "About 12 min left for " + name + leave);
        CHECK(messages({.all = Stage::Loading}) == "Comparing " + name + " with the server's" + leave);
        SavedNow waits = loads(720);
        waits.waits = "It waits until your games are downloaded.";
        CHECK(messages(waits) == waits.waits);
        CHECK(messages(loads(720), comes_next()) == "About 12 min left for " + name + leave);
        // The page of the one that waits says nothing about the other's time.
        const CoversNow now = lists ? CoversNow{loads(720), comes_next()} : CoversNow{comes_next(), loads(720)};
        const Shown next(lists ? Of::Covers : Of::Lists, now);
        CHECK(next.message() == (lists ? "The covers" : "The game lists") + std::string(" come after ") + name + leave && !next.page.warns());
    }
}

// The other part's trouble is on the first page and on its own.
TEST(a_part_says_only_what_concerns_it) {
    for (const bool lists : {true, false}) {
        const Of own = lists ? Of::Lists : Of::Covers, other = lists ? Of::Covers : Of::Lists;
        const std::string rest = Shown(other).message();
        for (const SavedNow& one : {SavedNow{.all = Stage::NoServer, .left = 5}, SavedNow{.nowhere = true}, SavedNow{.noRoom = true}, loads(720)}) {
            const CoversNow now = only(lists, one);
            const Shown there(other, now), here(own, now), both(Of::Both, now);
            CHECK(there.message() == rest && !there.page.warns());
            CHECK(here.message() != Shown(own).message() && here.message() == both.message() && here.page.warns() == both.page.warns());
        }
    }
    // Both have stopped: the first page tells of the lists, as always.
    const CoversNow now = {{.all = Stage::NoServer, .left = 5}, {.all = Stage::NoRoom, .left = 5}};
    CHECK(Shown(Of::Both, now).message() == Shown(Of::Lists, now).message());
    CHECK(Shown(Of::Covers, now).message() == "No more covers are saved: 64 MB on the memory stick always stay free.");
    CHECK(Shown(Of::Covers, now, "ef0:").message() == "No more covers are saved: 64 MB in the System Storage always stay free.");
}

TEST(told_until_the_next_change) {
    Shown part(Of::Covers, only(false, {.all = Stage::NoServer, .used = 0}));
    CHECK(part.page.warns());
    part.page.tell("The saved covers are deleted.");
    part.page.update(only(false, {.used = 0}));
    CHECK(part.message() == "The saved covers are deleted." && !part.page.warns());
    part.page.tell("");
    CHECK(part.message() == Shown(Of::Covers).message());
}

TEST_MAIN
