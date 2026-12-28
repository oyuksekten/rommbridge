// The page "Sort and filter".
#include "../check.hpp"
#include "../../core/source/filter_page.hpp"

using rb::FilterPage;
using rb::Key;
using rb::SortAndFilter;
using Here = rb::GameFilter::Here;
using Strings = std::vector<std::string>;

namespace {

const rb::RomValues values{{"Action", "Puzzle"}, {"1", "1-2"}, {"Europe", "Japan"}};

// With what is opened from it, as App does that.
struct Shown {
    std::optional<SortAndFilter> used;
    std::unique_ptr<rb::PickPage> pick;
    FilterPage page;
    explicit Shown(SortAndFilter now = {}, bool filled = true)
        : page("PSP", std::move(now),
               [this](FilterPage::Values all) {
                   pick = std::make_unique<rb::PickPage>(all, [this, all](size_t place) {
                       page.picked(all, place);
                       pick = nullptr;
                   });
               },
               [this](SortAndFilter chosen) { used = std::move(chosen); }) {
        if (filled) page.fill(values);
    }
    static size_t row_of(const rb::OwnPage& own, const std::string& text) {
        const auto found = std::ranges::find(own.page().rows, text, &rb::Row::text);
        return static_cast<size_t>(found - own.page().rows.begin());
    }
    static void go(rb::OwnPage& own, const std::string& text) {
        own.move(-100);
        own.move(static_cast<int>(row_of(own, text)));
        CHECK(own.page().rows.at(own.page().cursor).text == text);
    }
    static void press(rb::OwnPage& own, const std::string& text) {
        go(own, text);
        if (const auto action = own.press(Key::Ok)) action();
    }
    void change(const std::string& text) { press(page, text); }
    void choose(const std::string& text, const std::string& value) {
        change(text);
        CHECK(pick && pick->page().title == text);
        press(*pick, value);
        CHECK(!pick);
    }
    std::string detail(const std::string& text) const {
        const size_t at = row_of(page, text);
        return at < page.page().rows.size() ? page.page().rows[at].detail : "no row";
    }
    Strings rows() const {
        Strings all;
        for (const rb::Row& row : page.page().rows) all.push_back(row.text);
        return all;
    }
    void leave() {
        if (const auto action = page.leave()) action();
    }
};

std::string label(const rb::OwnPage& page, Key key) {
    for (const auto& [one, text] : page.keys())
        if (one == key) return text;
    return "";
}

}  // namespace

TEST(what_it_has) {
    Shown shown;
    CHECK((shown.rows() == Strings{"Sort by", "On this PSP", "Fits in the free space", "Favourites", "Genre", "Players", "Region", "Favourites in RomM", "Clear filters"}));
    CHECK(shown.page.page().title == "Sort and filter" && shown.page.page().detail == "PSP");
    CHECK(shown.detail("Sort by") == "Name A-Z" && shown.detail("On this PSP") == "Any" && shown.detail("Fits in the free space") == "Any");
    CHECK(shown.detail("Genre") == "Any" && shown.detail("Favourites in RomM") == "Off" && label(shown.page, Key::Back) == "Back");
    shown.leave();
    CHECK(!shown.used);
}

TEST(each_row) {
    Shown shown;
    for (const char* now : {"Yes", "No", "Any", "Yes", "No"}) {
        shown.change("On this PSP");
        CHECK(shown.detail("On this PSP") == now);
    }
    shown.change("Fits in the free space");
    shown.change("Favourites");
    CHECK(shown.detail("Favourites") == "Yes" && shown.detail("Favourites in RomM") == "Off");
    shown.change("Favourites in RomM");
    CHECK(shown.detail("Fits in the free space") == "Yes" && shown.detail("Favourites in RomM") == "On");
    shown.choose("Sort by", "Largest first");
    shown.choose("Genre", "Puzzle");
    shown.choose("Players", "1-2");
    shown.choose("Region", "Europe");
    CHECK(shown.detail("Sort by") == "Largest first" && shown.detail("Genre") == "Puzzle" && shown.detail("Players") == "1-2" && shown.detail("Region") == "Europe");
    CHECK(!shown.used && label(shown.page, Key::Back) == "Show the games");
    shown.leave();
    const rb::GameFilter all{Here::No, true, true, {"Puzzle", "1-2", "Europe", true}};
    CHECK(shown.used == SortAndFilter(rb::Sort::Largest, all));
    // Clearing leaves the order alone.
    shown.change("Clear filters");
    CHECK(shown.page.page().rows.size() == 9 && shown.detail("Genre") == "Any" && shown.detail("Favourites") == "Any" && shown.detail("Sort by") == "Largest first");
    shown.leave();
    CHECK(shown.used == SortAndFilter(rb::Sort::Largest));
}

TEST(what_is_on_has_the_tick) {
    Shown shown({rb::Sort::Added, {.server = {.genre = "Puzzle"}}});
    shown.change("Genre");
    CHECK(shown.pick->page().cursor == 2 && shown.pick->page().rows.at(2).tick == rb::Tick::On && shown.pick->page().rows.at(0).tick == rb::Tick::Off);
    Shown::press(*shown.pick, "Any");
    CHECK(shown.detail("Genre") == "Any");
    shown.choose("Genre", "Puzzle");
    shown.leave();
    CHECK(!shown.used);  // as before
}

TEST(before_the_server_has_answered) {
    Shown shown({rb::Sort::NameUp, {.server = {.region = "Japan"}}}, false);
    CHECK(shown.detail("Genre") == "Loading" && shown.detail("Region") == "Japan" && shown.rows().size() == 9);
    shown.change("Genre");
    CHECK(!shown.pick && label(shown.page, Key::Ok).empty());
    Shown::go(shown.page, "Favourites in RomM");
    // Without any genres and players. The cursor stays on its row.
    shown.page.fill({{}, {}, {"Europe"}});
    CHECK((shown.rows() == Strings{"Sort by", "On this PSP", "Fits in the free space", "Favourites", "Region", "Favourites in RomM", "Clear filters"}));
    CHECK(shown.page.page().rows.at(shown.page.page().cursor).text == "Favourites in RomM");
    // One that no game has any more can be seen and taken off.
    shown.change("Region");
    CHECK(shown.pick->page().rows.size() == 3 && shown.pick->page().cursor == 2 && shown.pick->page().rows.at(2).text == "Japan");
    // The server's values can come while they are shown.
    shown.page.fill({{}, {}, {"Asia", "Europe"}});
    Shown::press(*shown.pick, "Europe");
    CHECK(shown.detail("Region") == "Europe");
}

TEST(no_answer) {
    Shown shown({}, false);
    Shown::go(shown.page, "Region");
    shown.page.fill({});
    CHECK((shown.rows() == Strings{"Sort by", "On this PSP", "Fits in the free space", "Favourites", "Favourites in RomM", "Clear filters"}));
    CHECK(shown.page.page().cursor == 0);
}

TEST_MAIN
