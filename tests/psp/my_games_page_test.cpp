// "Sort and filter" of My games.
#include "../check.hpp"
#include "../../core/source/filter_page.hpp"
#include "../../core/source/my_games_page.hpp"

using rb::Key;
using rb::MyFilterPage;
using rb::MySort;
using rb::MyView;

namespace {

struct Shown {
    std::optional<MyFilterPage::Values> open;
    std::optional<MyView> used;
    MyFilterPage page;
    explicit Shown(MyView now = {}, std::vector<std::string> consoles = {"Game Boy", "PlayStation"})
        : page("My games", true, std::move(now), std::move(consoles), [this](MyFilterPage::Values all) { open = std::move(all); }, [this](MyView chosen) { used = std::move(chosen); }) {}
    void press(const std::string& text) {
        page.move(-9);
        while (page.page().rows.at(page.page().cursor).text != text) page.move(1);
        if (const auto action = page.press(Key::Ok)) action();
    }
    void choose(const std::string& text, const std::string& value) {
        press(text);
        CHECK(open && open->title == text);
        const auto found = std::ranges::find(open->names, value);
        CHECK(found != open->names.end());
        page.picked(*open, static_cast<size_t>(found - open->names.begin()));
    }
    std::string detail(size_t row) const { return page.page().rows.at(row).detail; }
    std::string back() const { return page.keys().back().second; }
    void leave() {
        if (const auto action = page.leave()) action();
    }
};

}  // namespace

TEST(what_is_chosen_is_used_when_the_page_closes) {
    Shown shown;
    CHECK(shown.detail(0) == "Last played" && shown.detail(1) == "Any" && shown.back() == "Back");
    shown.choose("Sort by", "Console");
    shown.choose("Console", "PlayStation");
    CHECK(shown.detail(0) == "Console" && shown.detail(1) == "PlayStation" && shown.back() == "Show the games" && !shown.used);
    shown.leave();
    CHECK(shown.used == MyView({MySort::Console, {.console = "PlayStation"}}));
}

TEST(nothing_new_is_nothing_to_do) {
    Shown shown({MySort::Name, {.console = "Game Boy"}});
    shown.press("Sort by");
    CHECK(shown.open->names.size() == 3 && shown.open->chosen == 1);
    shown.press("Console");
    CHECK(shown.open->chosen == 1);
    shown.leave();
    CHECK(!shown.used);
    shown.press("Clear filters");
    CHECK(shown.page.keys().front().second == "Clear");
    shown.leave();
    CHECK(shown.used == MyView({MySort::Name, {}}));
}

TEST(only_those_that_are_not_in_romm) {
    Shown shown;
    CHECK(shown.detail(3) == "Any");
    shown.press("Not in RomM");
    CHECK(shown.detail(3) == "Yes" && !shown.open && shown.page.keys().front().second == "Change" && shown.back() == "Show the games");
    shown.leave();
    CHECK(shown.used == MyView({MySort::Played, {.notInRomm = true}}));
    shown.press("Not in RomM");
    CHECK(shown.detail(3) == "Any" && shown.back() == "Back");
    shown.press("Not in RomM");
    shown.press("Clear filters");
    CHECK(shown.detail(3) == "Any");
}

TEST(only_favourites) {
    Shown shown;
    CHECK(shown.page.page().rows.at(2).text == "Favourites" && shown.detail(2) == "Any");
    shown.press("Favourites");
    CHECK(shown.detail(2) == "Yes" && !shown.open);
    shown.leave();
    CHECK(shown.used == MyView({MySort::Played, {.favourites = true}}));
    // In the list of the favourites there is nothing to choose.
    const MyFilterPage theirs("Favourites", false, {}, {}, nullptr, nullptr);
    CHECK(theirs.page().rows.size() == 4 && theirs.page().rows.at(2).text == "Not in RomM" && theirs.page().detail == "Favourites");
}

TEST(what_is_on) {
    CHECK(rb::filter_text({.notInRomm = true}, "") == "Not in RomM" && rb::filter_text({.favourites = true, .notInRomm = true}, "PSP") == "PSP, favourites, not in RomM");
    CHECK(rb::filter_text({.favourites = true}, "") == "Favourites" && rb::filter_text({}, "PSP") == "PSP");
}

// Its last game was deleted.
TEST(a_console_without_games_stays_in_the_list_while_it_is_on) {
    Shown shown({MySort::Played, {.console = "Lynx"}});
    shown.press("Console");
    CHECK(shown.open->names.size() == 4 && shown.open->chosen == 3 && shown.open->names[3] == "Lynx");
}

TEST(the_page_for_one_value) {
    std::optional<size_t> picked;
    rb::PickPage page("Console", {"Any", "Game Boy"}, 1, [&](size_t place) { picked = place; });
    CHECK(page.page().title == "Console" && page.page().cursor == 1 && page.page().rows.at(1).tick == rb::Tick::On);
    page.press(Key::Ok)();
    CHECK(picked == 1);
}

TEST_MAIN
