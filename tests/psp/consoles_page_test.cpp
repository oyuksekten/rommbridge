// The page on which the player ticks consoles before "Download all covers" and "Download all game lists".
#include "../check.hpp"
#include "../../core/source/consoles_page.hpp"

using rb::ConsolesPage;
using rb::Key;
using rb::Row;
using rb::Tick;
using Of = ConsolesPage::Of;

namespace {

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

constexpr uint64_t MB = 1 << 20, spare = 64 * MB;

struct Shown {
    int went = 0;
    ConsolesPage page;
    explicit Shown(Of of, std::vector<rb::ConsoleChoice> consoles = {{4, "PSP", 100}, {7, "Wonder", 10}, {2, "Super Nintendo", 40}})
        : page(of, std::move(consoles), "ms0:", 1000, [this] { ++went; }) {}
    const std::vector<Row>& rows() const { return page.page().rows; }
    Shown& press(Key key) {
        if (const auto action = page.press(key)) action();
        return *this;
    }
    Shown& tick(int console) {
        page.move(-10);
        page.move(console);
        return press(Key::Ok);
    }
    Shown& count_all(size_t saved = 0) {
        while (const auto next = page.to_count()) page.counted(*next, saved, 0);
        return *this;
    }
};

}  // namespace

TEST(ticking) {
    Shown shown(Of::Covers);
    CHECK(shown.rows().size() == 4 && shown.rows()[0].text == "All consoles" && shown.rows()[0].before == "150 games" && shown.page.all_ticked());
    shown.tick(2);
    CHECK(shown.rows()[2].tick == Tick::Off && shown.rows()[0].tick == Tick::Off && shown.page.ticked() == (std::vector{4, 2}));
    CHECK(shown.page.page().detail == "2 of 3 consoles" && shown.page.page().cursor == 2);
    shown.tick(0);
    CHECK(shown.page.all_ticked() && shown.page.page().detail == "all 3 consoles");
    shown.tick(0);
    CHECK(shown.page.ticked().empty() && shown.page.bar() == "None chosen");
    shown.tick(1).tick(2).tick(3);
    CHECK(shown.page.all_ticked() && shown.rows()[0].tick == Tick::On);
}

TEST(the_ticked_ones_are_counted_first) {
    Shown shown(Of::Both);
    shown.tick(1);
    const auto next = [&] {
        const auto count = shown.page.to_count();
        if (count) shown.page.counted(*count, 0, 0);
        return count.value_or(ConsolesPage::Count{});
    };
    CHECK(next() == ConsolesPage::Count(7, true) && next() == ConsolesPage::Count(7, false) && next() == ConsolesPage::Count(2, true));
    CHECK(shown.page.bar() == "Counting" && shown.rows()[2].detail != "..." && shown.rows()[3].detail == "...");
    CHECK(next() == ConsolesPage::Count(2, false) && shown.page.bar() != "Counting");
    CHECK(next() == ConsolesPage::Count(4, true) && next() == ConsolesPage::Count(4, false) && !shown.page.to_count());
}

TEST(the_sum_and_the_room) {
    Shown shown(Of::Covers);
    shown.page.measured(spare + 3 * MB, MB / 10);
    shown.page.counted({4}, 90, 4);  // six are missing, and four have none
    shown.page.counted({7}, 10, 0);
    shown.page.counted({2}, 0, 0);
    CHECK(shown.rows()[2].detail == "Saved" && shown.page.covers()->count == 46 && shown.page.covers()->without == 4 && !shown.page.lists());
    CHECK(shown.page.bar().ends_with(" free: too much") && has(shown.page.page().message, "64 MB on the memory stick always stay free."));
    shown.tick(3);
    CHECK(shown.page.covers()->count == 6 && shown.page.bar().ends_with(" free: fits") && shown.page.page().message.empty());
    // Without the free bytes nobody can say that.
    shown.tick(3);
    shown.page.measured(0, MB / 10);
    CHECK(shown.page.bar() == "About 4.6 MB" && shown.page.page().message.empty());
}

TEST(going_on) {
    Shown shown(Of::Lists);
    shown.press(Key::Downloads);
    CHECK(shown.went == 0 && has(shown.page.page().message, "Counting") && !shown.page.take_ready());
    shown.count_all();
    CHECK(shown.page.take_ready() && !shown.page.take_ready());
    CHECK(shown.page.take_request() && !shown.page.take_request() && shown.page.page().message.empty());
    shown.press(Key::Downloads);
    CHECK(shown.went == 1 && has(shown.page.page().message, "Counting"));
    shown.press(Key::Downloads);
    CHECK(shown.went == 2 && shown.page.take_request() && !shown.page.take_request());
    shown.tick(0).press(Key::Downloads);
    CHECK(shown.went == 2 && !shown.page.take_request() && shown.page.page().message == "Choose at least one console.");
    // Another choice while it counts isn't gone on with.
    Shown other(Of::Lists);
    other.press(Key::Downloads).tick(1).count_all();
    CHECK(!other.page.take_ready());
    // An arrow doesn't change what was asked for.
    Shown moved(Of::Lists);
    moved.press(Key::Downloads).page.move(1);
    CHECK(moved.page.page().cursor == 1 && has(moved.page.page().message, "Counting"));
    moved.count_all();
    moved.page.move(1);
    CHECK(moved.page.take_ready());
    moved.page.move(-1);
    CHECK(moved.page.take_request() && moved.page.page().cursor == 1);
}

// Such as one that was begun for the page before this one.
TEST(a_count_of_the_other_kind) {
    Shown shown(Of::Covers);
    shown.count_all().page.measured(0, 1000);
    const std::string before = shown.rows()[1].detail;
    shown.page.counted({4, true}, 0, 0);
    CHECK(before != "..." && shown.rows()[1].detail == before);
}

TEST(a_drive_that_can_not_be_read) {
    Shown shown(Of::Lists);
    shown.press(Key::Downloads);
    shown.page.count_failed();
    CHECK(!shown.page.to_count() && has(shown.page.page().message, "can't be read now. Try again."));
    shown.press(Key::Downloads);
    CHECK(shown.page.to_count());
    shown.count_all();
    CHECK(shown.page.take_ready());
}

TEST_MAIN
