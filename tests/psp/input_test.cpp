#include "input.hpp"

#include "app_tools_psp.hpp"

using Presses = std::vector<Press>;

namespace {

View with_keys(std::initializer_list<Key> keys, Kind kind = Kind::Rows) {
    View view;
    view.kind = kind;
    for (const Key key : keys) view.keys.emplace_back(key, "x");
    return view;
}
const View library = with_keys({Key::Ok, Key::Select, Key::Search, Key::NextLetter, Key::Back, Key::ChangeView, Key::Sort, Key::Next, Key::Downloads}, Kind::Library);
const View home = with_keys({Key::Ok, Key::Search, Key::NextTab, Key::Downloads}, Kind::Home);
const View downloads = with_keys({Key::Ok, Key::Select, Key::ChangeView, Key::NextTab, Key::Back}, Kind::Downloads);

// What a short press of one button gives, from its start until it is let go.
Presses tap(Buttons& buttons, uint32_t button, const View& view, int64_t at = 0) {
    Presses all = buttons.press(button, at, view);
    for (const Press& one : buttons.press(0, at + 50, view)) all.push_back(one);
    return all;
}
Presses tap(uint32_t button, const View& view) {
    Buttons buttons(false);
    return tap(buttons, button, view);
}
// All that comes while it stays down, each 10 ms.
Presses hold(Buttons& buttons, uint32_t button, const View& view, int64_t from, int64_t to) {
    Presses all;
    for (int64_t ms = from; ms <= to; ms += 10)
        for (const Press& one : buttons.press(button, ms, view)) all.push_back(one);
    return all;
}

}  // namespace

TEST(each_button_has_its_key) {
    const std::pair<uint32_t, Key> meanings[] = {
        {PadCross, Key::Ok}, {PadCircle, Key::Back}, {PadSquare, Key::Select}, {PadTriangle, Key::Search}, {PadStart, Key::Downloads},
        {PadUp, Key::Up},    {PadDown, Key::Down},   {PadLeft, Key::Left},     {PadRight, Key::Right}};
    for (const auto& [button, key] : meanings) CHECK((tap(button, library) == Presses{{key, false}}));
    Buttons japan(true);
    CHECK((tap(japan, PadCircle, home) == Presses{{Key::Ok}}) && (tap(japan, PadCross, home, 100) == Presses{{Key::Back}}));
}

TEST(l_and_r_page_or_change_the_tab) {
    CHECK((tap(PadL, library) == Presses{{Key::Previous}}) && (tap(PadR, library) == Presses{{Key::Next}}));
    CHECK((tap(PadL, home) == Presses{{Key::PreviousTab}}) && (tap(PadR, home) == Presses{{Key::NextTab}}));
}

// With the real App: from a library and a game's page, L and R never leave it.
TEST(l_and_r_in_the_app) {
    Psp psp;
    psp.start();
    const auto tapped = [&](uint32_t button) {
        for (const Press& one : tap(button, psp.view())) psp.press(one.key);
        return psp.view().title;
    };
    CHECK(tapped(PadR) == "Downloads" && tapped(PadR) == "Settings" && tapped(PadL) == "Downloads" && tapped(PadL) == "RomMBridge");
    psp.open_library();
    CHECK(tapped(PadR) == "PSP" && psp.view().cursor == 2 && tapped(PadL) == "PSP" && psp.view().cursor == 0);
    CHECK(tapped(PadStart) == "Downloads" && start_turns_screen_off(psp.view()));
}

TEST(only_arrows_and_shoulder_buttons_repeat) {
    for (const auto& [button, key] : {std::pair{PadDown, Key::Down}, {PadUp, Key::Up}, {PadLeft, Key::Left}, {PadRight, Key::Right}, {PadR, Key::Next}, {PadL, Key::Previous}}) {
        Buttons buttons(false);
        const Presses all = hold(buttons, button, library, 1000, 2000);
        CHECK(all.size() == 1 + 7 && all[0] == (Press{key, false}));  // at once, after 400 ms and then each 90 ms
        for (size_t i = 1; i < all.size(); ++i) CHECK(all[i] == (Press{key, true}));
    }
    for (const uint32_t button : {PadCross, PadCircle, PadSquare, PadTriangle, PadStart}) {
        Buttons buttons(false);
        CHECK(hold(buttons, button, library, 0, 3000).size() == 1);
    }
    Buttons slow(false);
    slow.press(PadDown, 0, library);
    CHECK((slow.press(PadDown, 5000, library) == Presses{{Key::Down, true}}));  // a long frame gives one
}

// Another button beside a held arrow is a press of its own.
TEST(a_second_button_is_not_a_repeat) {
    Buttons buttons(false);
    hold(buttons, PadDown, library, 0, 390);
    CHECK((buttons.press(PadDown | PadCross, 400, library) == Presses{{Key::Down, true}, {Key::Ok, false}}));
    CHECK((buttons.press(PadDown | PadR, 410, library) == Presses{{Key::Next, false}}));
}

TEST(a_held_key_stays_before_the_answer_that_deletes) {
    Psp psp;
    psp.add("Large", 1'000'000);
    psp.fill_stick({"Own"}, 700'000);
    psp.start();
    psp.download_one("Large").press({Key::Ok, Key::Downloads});
    CHECK(psp.view().title == "Delete 1 game?");
    Buttons buttons(false);
    buttons.press(0, 0, psp.view());
    for (int64_t ms = 1010; ms < 4000; ms += 10)
        for (const Press& one : buttons.press(PadRight, ms, psp.view())) {
            if (one.repeated) psp.app->key(one.key, true);
        }
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "Go back");
}

TEST(select_changes_the_view_or_opens_the_order) {
    CHECK((tap(PadSelect, library) == Presses{{Key::ChangeView}}));
    Buttons buttons(false);
    CHECK(hold(buttons, PadSelect, library, 0, sortHold - 10).empty());
    CHECK((buttons.press(PadSelect, sortHold, library) == Presses{{Key::Sort}}));  // still held
    CHECK(hold(buttons, PadSelect, library, sortHold + 10, 3000).empty() && buttons.press(0, 3010, library).empty());
    CHECK((tap(buttons, PadSelect, library, 4000) == Presses{{Key::ChangeView}}));
    // The page changed meanwhile, so letting go does nothing there.
    buttons.press(PadSelect, 5000, library);
    CHECK(buttons.press(PadSelect, 5010, home).empty() && buttons.press(0, 5020, home).empty());
    // A long frame can end after both.
    buttons.press(PadSelect, 6000, library);
    CHECK((buttons.press(0, 6000 + sortHold, library) == Presses{{Key::Sort}}));
}

TEST(select_clears_finished_games_at_once) {
    Buttons buttons(false);
    CHECK((buttons.press(PadSelect, 0, downloads) == Presses{{Key::ChangeView}}));
    CHECK(hold(buttons, PadSelect, downloads, 10, 2000).empty() && buttons.press(0, 2010, downloads).empty());
}

TEST(start_turns_the_screen_off_only_on_downloads) {
    CHECK(!start_turns_screen_off(home) && !start_turns_screen_off(library));
    Buttons buttons(false);
    CHECK(tap(buttons, PadStart, downloads).empty() && !buttons.screen_on());
    View options = with_keys({Key::Ok, Key::Back});
    buttons.screen_is_on();
    CHECK((tap(buttons, PadStart, options, 100) == Presses{{Key::Downloads}}) && buttons.screen_on());
}

TEST(any_button_only_turns_the_screen_on) {
    for (uint32_t button = 1; button <= PadSquare; button <<= 1) {
        if (!(button & allButtons)) continue;
        Buttons buttons(false);
        buttons.press(PadStart, 0, downloads);
        CHECK(!buttons.screen_on() && hold(buttons, PadStart, downloads, 10, 900).empty() && !buttons.screen_on());  // the same press
        buttons.press(0, 1000, downloads);
        CHECK(buttons.press(button, 1010, downloads).empty() && buttons.screen_on());
        CHECK(hold(buttons, button, downloads, 1020, 3000).empty() && buttons.press(0, 3010, downloads).empty() && buttons.screen_on());
        CHECK((tap(buttons, PadCross, downloads, 3020) == Presses{{Key::Ok}}));
    }
}

TEST(other_buttons_mean_nothing) {
    Buttons buttons(false);
    buttons.press(PadStart, 0, downloads);
    buttons.press(0, 10, downloads);
    for (const uint32_t other : {0x10000u, 0x20000u, 0x100000u, 0x200000u, 0x800000u, 0x1000000u})
        CHECK(buttons.press(other, 20, downloads).empty() && !buttons.screen_on());
    CHECK(buttons.last_used() == 0);
}

TEST(the_last_use_is_known) {
    Buttons buttons(false);
    buttons.press(0, 500, home);
    CHECK(buttons.last_used() == 0);
    hold(buttons, PadDown, home, 1000, 1500);
    buttons.press(0, 9000, home);
    CHECK(buttons.last_used() == 1500);
    buttons.press(PadCross, 9500, home, false);
    CHECK(buttons.last_used() == 9500);
}

TEST(not_listening) {
    Buttons buttons(false);
    CHECK(buttons.press(PadCross | PadDown, 0, home, false).empty());
    CHECK(buttons.press(PadCross | PadDown, 10, home).empty() && buttons.press(PadCross | PadDown, 2000, home).empty());
    CHECK(buttons.press(0, 2010, home).empty());
    CHECK((buttons.press(PadCross | PadDown, 2020, home) == Presses{{Key::Down}, {Key::Ok}}));
    // SELECT went down before the window opened.
    buttons.press(0, 3000, library);
    buttons.press(PadSelect, 3010, library);
    buttons.press(PadSelect, 3020, library, false);
    CHECK(buttons.press(PadSelect, 9000, library).empty() && buttons.press(0, 9010, library).empty());
}

// START turns it off, and what else is down then does nothing until it was let go.
TEST(the_screen_goes_off_with_a_button_held) {
    for (const uint32_t other : {PadR, PadL, PadDown, PadUp, PadCross, PadSquare, PadSelect})
        for (const int64_t before : {0, 500}) {  // together, or it was down already
            Buttons buttons(false);
            if (before > 0) hold(buttons, other, downloads, 0, before);
            CHECK(buttons.press(other | PadStart, before + 10, downloads).empty() && !buttons.screen_on());
            CHECK(hold(buttons, other | PadStart, downloads, before + 20, 2000).empty());
            CHECK(hold(buttons, other, downloads, 2010, 4000).empty() && !buttons.screen_on());
            buttons.press(0, 4010, downloads);
            CHECK(!buttons.screen_on() && buttons.press(other, 4020, downloads).empty() && buttons.screen_on());
        }
}

TEST(the_stick_is_four_arrows) {
    const auto arrow = [](int x, int y) {
        Stick stick;
        stick.arrow(128, 128, 0);
        return stick.arrow(x, y, 10);
    };
    CHECK(arrow(128, 128) == 0 && arrow(90, 160) == 0);
    CHECK(arrow(0, 100) == PadLeft && arrow(255, 160) == PadRight && arrow(60, 0) == PadUp && arrow(190, 255) == PadDown);
}

// The numbers shake by some points, also while the player holds it still.
TEST(a_stick_that_shakes_is_one_press) {
    Stick stick;
    Buttons buttons(false);
    int presses = 0, repeats = 0;
    const auto run = [&](int64_t from, int64_t to, auto place) {
        presses = repeats = 0;
        for (int64_t ms = from; ms < to; ms += 10) {
            const auto [x, y] = place(ms / 10 % 2 == 0);
            for (const Press& one : buttons.press(stick.arrow(x, y, ms), ms, library)) ++(one.repeated ? repeats : presses);
        }
    };
    using Place = std::pair<int, int>;
    run(0, 100, [](bool) { return Place(128, 128); });
    run(100, 2000, [](bool even) { return Place(128, even ? 188 : 204); });  // at the border
    CHECK(presses == 1 && repeats > 10);
    run(2000, 2100, [](bool) { return Place(130, 140); });
    run(2100, 4000, [](bool even) { return Place(even ? 214 : 206, 210); });  // between down and right
    CHECK(presses == 1 && repeats > 10);
    run(4000, 4100, [](bool) { return Place(128, 128); });
    run(4100, 4200, [](bool) { return Place(128, 255); });
    run(4200, 4300, [](bool) { return Place(255, 128); });  // from down to right without a stop
    CHECK(presses == 1);
}

// A worn stick must not look like a player, or the PSP never sleeps by itself.
TEST(a_stick_that_rests_outside_the_middle) {
    Stick stick;
    for (int64_t ms = 0; ms < 60'000; ms += 100) CHECK(stick.arrow(128, 215, ms) == 0);
    CHECK(stick.arrow(128, 130, 60'000) == 0 && stick.arrow(128, 215, 60'100) == PadDown);  // it was let go once

    Buttons buttons(false);
    Stick later;
    later.arrow(128, 128, 0);
    for (int64_t ms = 1000; ms < 300'000; ms += 100) buttons.press(later.arrow(128, 215, ms), ms, library);
    CHECK(buttons.last_used() >= 1000 + 15'000 && buttons.last_used() <= 1000 + 60'000);  // long lists are scrolled that way
    CHECK(later.arrow(215, 128, 300'000) == 0);  // the middle comes first
    later.arrow(128, 128, 300'100);
    CHECK(later.arrow(215, 128, 300'200) == PadRight);
}

TEST(keyboard_belongs_to_one_request) {
    const std::optional<rb::Keyboard> search = rb::Keyboard{"Search", ""}, address = rb::Keyboard{"Address", ""};
    KeyboardRequest request;
    request.opened(*search);
    CHECK(request.wanted(search) && request.wanted(search));
    CHECK(!request.wanted(address) && !request.wanted(search));  // once it is over it stays over
}

TEST_MAIN
