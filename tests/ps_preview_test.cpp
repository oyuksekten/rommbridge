#include "check.hpp"
#include "ps_server_keys.hpp"
#include "../ps5/standalone/buttons.hpp"
#include "../shared/ui/ps/preview_draw.hpp"

#include <initializer_list>
using namespace rb::preview;

namespace {
void press(Screens& s, std::initializer_list<Key> keys) {
    for (Key key : keys) s.press(key);
}
}

TEST(home_tiles_and_controller_back) {
    Screens s(true);
    CHECK(s.page() == Page::Home && s.rows() == 2 && !s.in_menu());
    press(s, {Key::Right, Key::Cross, Key::Right, Key::Cross});
    CHECK(s.page() == Page::Library && s.details() == perConsole + 1);
    press(s, {Key::Circle, Key::Circle});
    CHECK(s.page() == Page::Home && s.row() == 1);
    s.press(Key::Circle);
    CHECK(s.in_menu());
    s.press(Key::Circle);
    CHECK(!s.in_menu() && s.page() == Page::Home && s.row() == 1);
    press(s, {Key::Circle, Key::Down, Key::Circle, Key::Cross});
    CHECK(s.page() == Page::Library && s.console() == 1);
}

TEST(ps4_only_offers_ps4_samples) {
    Screens s(false);
    CHECK(s.rows() == 1);
    press(s, {Key::Right, Key::Cross});
    CHECK(s.rows() == perConsole);
    press(s, {Key::Circle, Key::Triangle, Key::Options});
    CHECK(s.search_all() && s.rows() == perConsole);
    for (int i = 0; i < s.rows(); ++i) CHECK(s.game(i) < perConsole);
}

TEST(cover_list_sort_page_letter_and_search) {
    Screens s(true);
    press(s, {Key::Cross, Key::Right, Key::Down, Key::View});
    CHECK(s.list() && s.current() == 6);
    s.press(Key::Sort);
    CHECK(s.row() == 3 && s.current() == 6 && s.reverse());
    press(s, {Key::L1, Key::R1});
    CHECK(s.row() == 8);
    press(s, {Key::Circle, Key::Triangle, Key::Right, Key::Right, Key::Cross, Key::Options});
    CHECK(s.search_all() && s.rows() > 2);
    for (int i = 0; i < s.rows(); ++i) CHECK(std::string_view(samples[s.game(i)].title).find_first_of("Cc") != std::string_view::npos);
    const int kept = s.current();
    s.press(Key::Sort);
    CHECK(s.current() == kept);
    s.press(Key::L1);
    const char initial = samples[s.current()].title[0];
    s.press(Key::R2);
    CHECK(samples[s.current()].title[0] != initial);
    s.press(Key::L2);
    CHECK(samples[s.current()].title[0] == initial);
    press(s, {Key::Triangle, Key::Cross, Key::Cross, Key::Cross, Key::Options});
    CHECK(!s.rows());
    press(s, {Key::Triangle, Key::Cross, Key::Square, Key::Options});
    CHECK(s.rows() == sampleCount);
}

TEST(multi_selection_and_files) {
    Screens s(true);
    press(s, {Key::Cross, Key::Square, Key::Right, Key::Square});
    CHECK(s.selected_count() == 2 && s.selected_size() == 22);
    press(s, {Key::Right, Key::Cross, Key::Down, Key::Cross, Key::Down, Key::Square});
    CHECK(!s.detail_choice().update && s.detail_choice().extra);
    press(s, {Key::Up, Key::Up, Key::Cross});
    CHECK(s.count() == 1 && s.choice(0).game == 2 && !s.choice(0).update && s.choice(0).extra);
    press(s, {Key::Cross, Key::Cross});
    CHECK(s.details() == 2 && s.count() == 1);
    press(s, {Key::Circle, Key::Options});
    CHECK(s.count() == 3 && !s.selected_count() && s.page() == Page::Downloads);
}

TEST(removal_requires_explicit_confirmation) {
    Screens s(true);
    press(s, {Key::Cross, Key::Square, Key::Right, Key::Square, Key::Options, Key::Cross});
    CHECK(s.count() == 2 && s.choice(0).paused && s.running() == 1);
    press(s, {Key::Triangle, Key::Down, Key::Down, Key::Cross});
    CHECK(s.card() == Card::Remove && !s.option());
    s.press(Key::Cross);
    CHECK(s.count() == 2 && s.card() == Card::None);
    press(s, {Key::Triangle, Key::Down, Key::Cross});
    CHECK(s.details() == 0 && s.page() == Page::Downloads);
    s.press(Key::Circle);
    press(s, {Key::Triangle, Key::Down, Key::Down, Key::Cross, Key::Down, Key::Cross});
    CHECK(s.count() == 1 && s.choice(0).game == 1);
    press(s, {Key::Triangle, Key::Down, Key::Down, Key::Cross, Key::Down, Key::Cross, Key::Triangle, Key::Cross});
    CHECK(!s.count() && s.row() == 0 && s.card() == Card::None);
}

TEST(progress_pauses_resumes_and_finishes_only_in_memory) {
    Screens s(true);
    press(s, {Key::Cross, Key::Square, Key::Right, Key::Square, Key::Options});
    s.advance(10);
    CHECK(s.choice(0).elapsed == 10 && s.choice(1).elapsed == 0);
    s.press(Key::Square);
    s.advance(1000);
    CHECK(s.running() < 0 && !s.installed(0));
    s.press(Key::Square);
    s.advance(27);
    CHECK(s.installed(0) && !s.installed(1) && s.choice(1).elapsed == 1);
    s.advance(200);
    press(s, {Key::Circle, Key::Down, Key::Cross});
    CHECK(s.page() == Page::Installed && s.rows() == 2);
    press(s, {Key::Down, Key::Cross});
    CHECK(s.details() == 1 && s.detail_choice().done());
    CHECK(!Screens(true).installed(0));
}

TEST(method_and_retention_are_captured_on_add) {
    Screens s(true);
    press(s, {Key::Circle, Key::Down, Key::Down, Key::Down, Key::Cross, Key::Down, Key::Cross, Key::Down, Key::Cross});
    CHECK(s.page() == Page::Settings && s.keep() && s.method() == Method::SaveFirst);
    press(s, {Key::Circle, Key::Circle, Key::Cross, Key::Square, Key::Options});
    press(s, {Key::Circle, Key::Down, Key::Down, Key::Cross, Key::Down, Key::Cross});
    CHECK(s.method() == Method::Stream && s.rows() == 2);
    press(s, {Key::Circle, Key::Circle, Key::Cross, Key::Cross});
    CHECK(s.detail_choice().method == Method::SaveFirst && s.detail_choice().keep);
    press(s, {Key::Circle, Key::Right, Key::Square, Key::Options});
    CHECK(s.count() == 2 && !s.choice(1).keep && s.choice(1).method == Method::Stream);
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
    for (int i = 0; i < 50000; ++i) {
        state = state * 1664525u + 1013904223u;
        s.press(static_cast<Key>(state >> 28));
        if (i % 10 == 0) s.advance(1);
        CHECK(s.menu_row() >= 0 && s.menu_row() < 4);
        CHECK(s.row() >= 0 && (s.rows() ? s.row() < s.rows() : !s.row()));
        CHECK(s.details() < 0 || (!s.in_menu() && s.details() < sampleCount));
        CHECK(s.count() >= 0 && s.count() <= sampleCount);
        CHECK(s.card() == Card::None || s.card() == Card::Search ||
              (s.card() == Card::Server && s.page() == Page::Settings && s.editor().key >= 0 && s.editor().key < 40) ||
              (s.page() == Page::Downloads && s.count()));
    }
}

TEST(https_server_address_validation) {
    for (const auto* value : {"localhost", "romm.example.org", "romm:1", "romm:65535", "192.0.2.1:8443", "a-b.test"})
        CHECK(ServerAddress::valid(value));
    for (const auto* value : {"", ".", ":80", "user@host", "https://host", "host/path", "host?key", "host#id", "host name",
                              "host:", "host:0", "host:01", "host:65536", "host:1:1", "host:-2", "host:a", "a..b", ".host",
                              "host.", "host.-a", "a-.b", "host_1", "0x7f000001", "127.1", "12345", "256.0.0.1", "01.0.0.1",
                              "1111111111111111111111111111111111111111111111111111111111111111.test"})
        CHECK(!ServerAddress::valid(value));
}

TEST(server_keyboard_and_one_request_at_a_time) {
    for (const bool ps5 : {true, false}) {
        Screens s(ps5);
        press(s, {Key::Circle, Key::Down, Key::Down, Key::Down, Key::Cross, Key::Cross});
        CHECK(s.page() == Page::Settings && s.card() == Card::Server);
        ServerAddress job;
        enter_address(s, "romm.example.org:");
        s.press(Key::Options);
        CHECK(s.editor().invalid && s.card() == Card::Server && !s.take_check(job));
        enter_address(s, "8442");
        s.press(Key::Square);
        enter_address(s, "3");
        s.press(Key::Options);
        CHECK(s.card() == Card::None && s.checking() && s.take_check(job));
        CHECK(std::string_view(job.host) == "romm.example.org:8443");
        s.press(Key::Cross);
        CHECK(s.card() == Card::None && !s.take_check(job));
        press(s, {Key::Down, Key::Cross, Key::Circle, Key::Circle});
        CHECK(s.page() == Page::Home && s.checking() && s.method() == Method::SaveFirst);
        s.checked({CheckState::Ready, "5.5.2"});
        CHECK(!s.checking());
        press(s, {Key::Circle, Key::Down, Key::Down, Key::Down, Key::Cross, Key::Cross});
        CHECK(std::string_view(s.editor().draft.host) == job.host);
        press(s, {Key::Square, Key::Circle});
        CHECK(std::string_view(s.server().host) == job.host && s.check().state == CheckState::Ready);
        press(s, {Key::Cross, Key::Options});
        CHECK(s.take_check(job));
        s.checked({CheckState::Failed});
        CHECK(s.check().state == CheckState::Failed && !s.checking());
        CHECK(!*Screens(ps5).server().host);
    }
}

TEST(server_keyboard_capacity_and_clear) {
    Screens s(true);
    press(s, {Key::Circle, Key::Down, Key::Down, Key::Down, Key::Cross, Key::Cross});
    for (int i = 0; i < 110; ++i) s.press(Key::Cross);
    CHECK(s.editor().full && std::strlen(s.editor().draft.host) == ServerAddress::capacity);
    s.press(Key::Square);
    CHECK(!s.editor().full && std::strlen(s.editor().draft.host) == ServerAddress::capacity - 1);
    for (int i = 0; i < 10; ++i) s.press(Key::Right);
    press(s, {Key::Down, Key::Down, Key::Cross});
    CHECK(!*s.editor().draft.host);
    s.press(Key::Circle);
    CHECK(!s.checking());
}

TEST_MAIN
