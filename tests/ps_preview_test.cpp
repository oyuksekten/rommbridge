#include "check.hpp"
#include "../ps5/standalone/buttons.hpp"
#include "../shared/ui/ps/preview_draw.hpp"

using namespace rb::preview;

TEST(home_library_details_and_back) {
    Screens s(true);
    s.press(Key::Cross);
    CHECK(!s.in_menu() && s.page() == Page::Library);
    s.press(Key::Down);
    s.press(Key::Cross);
    CHECK(s.details() && s.row() == 1);
    s.press(Key::Up);
    CHECK(s.row() == 1);
    CHECK(!s.press(Key::Circle) && !s.details());
    CHECK(!s.press(Key::Circle) && s.in_menu());
    CHECK(!s.press(Key::Circle) && s.page() == Page::Home);
    CHECK(s.press(Key::Circle));
}

TEST(ps4_only_offers_ps4_samples) {
    for (bool ps5 : {false, true}) {
        Screens s(ps5);
        s.press(Key::Cross);
        CHECK(s.rows() == (ps5 ? 6 : 3));
        for (int i = 0; i < sampleCount + 2; ++i) {
            if (!ps5) CHECK(std::string_view(samples[s.row()].platform) == "PS4");
            s.press(Key::Cross);
            s.press(Key::Cross);
            s.press(Key::Left);
            if (s.in_menu()) s.press(Key::Right);
            s.press(Key::Down);
        }
        CHECK(s.count() == s.rows());
        CHECK(s.row() == s.rows() - 1);
    }
}

TEST(duplicates_and_removal) {
    Screens s(true);
    s.press(Key::Cross);
    for (int i = 0; i < 3; ++i) {
        s.press(Key::Cross);
        s.press(Key::Cross);
        if (i < 2) s.press(Key::Down);
    }
    s.press(Key::Cross);
    s.press(Key::Cross);
    CHECK(s.count() == 3 && s.details());
    s.press(Key::Options);
    CHECK(s.page() == Page::Downloads && s.in_menu() && !s.details());
    s.press(Key::Cross);
    s.press(Key::Down);
    s.press(Key::Cross);
    CHECK(s.choice(1).game == 2 && !s.queued(1));
    s.press(Key::Cross);
    CHECK(s.row() == 0 && s.count() == 1);
    s.press(Key::Cross);
    CHECK(s.in_menu() && s.count() == 0);
    s.press(Key::Cross);
    CHECK(s.in_menu() && !s.count());
}

TEST(method_and_retention_are_captured_on_add) {
    Screens s(true);
    s.press(Key::Options);
    s.press(Key::Down);
    s.press(Key::Cross);
    CHECK(s.in_menu() && s.page() == Page::Installed);
    s.press(Key::Down);
    s.press(Key::Cross);
    CHECK(s.rows() == 1);
    s.press(Key::Cross);
    CHECK(s.rows() == 2);
    s.press(Key::Down);
    s.press(Key::Cross);
    CHECK(s.keep());
    for (int i = 0; i < 2; ++i) {
        s.press(Key::Circle);
        s.press(Key::Circle);
        s.press(Key::Cross);
        if (i) s.press(Key::Down);
        s.press(Key::Cross);
        s.press(Key::Cross);
        s.press(Key::Options);
        s.press(Key::Down);
        s.press(Key::Down);
        s.press(Key::Cross);
        s.press(Key::Cross);
    }
    CHECK(s.count() == 2);
    CHECK(s.choice(0).method == Method::SaveFirst && s.choice(0).keep);
    CHECK(s.choice(1).method == Method::Stream && !s.choice(1).keep);
    CHECK(s.method() == Method::SaveFirst);
    CHECK(s.for_game(0).keep);
    CHECK(s.for_game(1).method == Method::Stream && !s.for_game(1).keep);
    CHECK(s.for_game(2).method == Method::SaveFirst && s.for_game(2).keep);
}

TEST(held_buttons_and_system_menu) {
    Buttons pad;
    CHECK(!pad.read(0x2000));
    CHECK(!pad.read(0));
    const Button* b = pad.read(0x4000);
    CHECK(b && b->key == Key::Cross);
    CHECK(!pad.read(0x4000));
    CHECK(!pad.read(0x80002000));
    CHECK(!pad.read(0x2000));
    CHECK(!pad.read(0));
    b = pad.read(0x6000);
    CHECK(b && b->key == Key::Circle);
    pad.reset();
    CHECK(!pad.read(0x4000));
}

TEST(repeated_input_keeps_focus_in_bounds) {
    Screens s(true);
    uint32_t state = 12345;
    for (int i = 0; i < 20000; ++i) {
        state = state * 1664525u + 1013904223u;
        if (s.press(static_cast<Key>(state >> 29))) s = Screens(true);
        CHECK(s.in_menu() || (s.row() >= 0 && s.row() < s.rows()));
        CHECK(!s.details() || (!s.in_menu() && s.page() == Page::Library));
        CHECK(s.count() >= 0 && s.count() <= sampleCount);
    }
}

TEST_MAIN
