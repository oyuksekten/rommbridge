#include "osk_text.hpp"

#include "check.hpp"
#include "notices.hpp"

#include <string>

namespace {

constexpr int same = 0, cancelled = 1, changed = 2;

std::string typed(const std::u16string& text) {
    OskText osk({"Search PSP", ""});
    std::ranges::copy(text, osk.typed.begin());
    CHECK(osk.answer(changed) == ps::Typed::Entered);
    return osk.text(changed);
}

}  // namespace

TEST(texts_for_the_keyboard) {
    const OskText osk({"Server address", "Ğüş İı € \xF0\x9F\x8E\xAE"});
    CHECK(std::u16string(osk.title.data()) == u"Server address");
    CHECK(std::u16string(osk.before.data()) == u"Ğüş İı € 🎮");
    CHECK(osk.typed.front() == 0);
}

TEST(texts_from_the_keyboard) {
    CHECK(typed(u"Ğüş İı € 🎮") == "Ğüş İı € \xF0\x9F\x8E\xAE" && typed(u"") == "");
    CHECK(typed({u'a', char16_t{0xD83C}, u'b'}) == "a\xEF\xBF\xBD" "b");
    CHECK(typed(std::u16string(OskText::longest, u'ş')).size() == 2 * OskText::longest);
}

TEST(long_texts_are_cut) {
    // The last place would hold only half of the last sign.
    const OskText osk({std::string(300, 't'), std::string(OskText::longest - 1, 'x') + "\xF0\x9F\x8E\xAE"});
    CHECK(std::u16string(osk.before.data()) == std::u16string(OskText::longest - 1, u'x'));
    CHECK(std::u16string(osk.title.data()).size() == osk.title.size() - 1);
}

// Then the PSP needn't have filled in the result.
TEST(the_same_text_as_before) {
    const std::string text(250, 'x');
    const OskText osk({"Server address", text});
    CHECK(osk.answer(same) == ps::Typed::Entered && osk.text(same) == text);
}

TEST(other_answers) {
    const OskText osk({"Server address", "x"});
    CHECK(osk.answer(cancelled) == ps::Typed::Cancelled);
    for (const int result : {-1, 3, static_cast<int>(0x80110000)}) CHECK(osk.answer(result) == ps::Typed::Failed);
}

// ---- What the program says by itself

TEST(models_that_can_not_run_it) {
    CHECK(model_problem(modelOne).find("too little memory") != std::string::npos);
    CHECK(model_problem(modelStreet).find("no Wi-Fi") != std::string::npos);
    for (const int model : {1, 2, 3, modelGo, 6, 8, -1}) CHECK(model_problem(model).empty());
}

// Starting the app again wouldn't help.
TEST(without_random_numbers_it_names_the_firmware) {
    CHECK(random_problem().find("needs the custom firmware ARK") != std::string::npos && random_problem().find("again") == std::string::npos);
}

TEST(notices_fit_the_psp) {
    using Trouble = Joiner::Trouble;
    CHECK(wifi_notice(Trouble::None).empty());
    CHECK(wifi_notice(Trouble::SwitchOff).find("switch") != std::string::npos);
    CHECK(!wifi_notice(Trouble::NothingChosen).empty() && !wifi_notice(Trouble::Failed).empty());
    CHECK(drive_notice() == "Memory stick out: put it back before closing, or lose changes.");
    const std::string before = rb::data_folder();
    rb::set_data_folder("ef0:/PSP/GAME/ROMMBRIDGE/data");
    CHECK(drive_notice() == "Can't read System Storage. Changes are lost if you close.");
    rb::set_data_folder(before);
}

TEST(a_notice_goes_by_itself) {
    Notice notice;
    CHECK(notice.at(0).empty());
    notice.say("one", 1000);
    CHECK(notice.at(1000) == "one" && notice.at(1000 + Notice::shown - 1) == "one" && notice.at(1000 + Notice::shown).empty());
    notice.say("two", 9000);
    notice.say("three", 9500);
    CHECK(notice.at(9000 + Notice::shown) == "three" && notice.at(9500 + Notice::shown).empty());
}

// The first real PSP-3000: 0.2 s before the app knew that it was awake the stick was away, and right after it was back.
TEST(a_stick_that_is_away_around_sleep_is_not_told) {
    for (const bool knowsOfSleep : {true, false}) {
        Notice notice;
        DriveWatch drive;
        CHECK(drive.due(0) && !drive.due(DriveWatch::every - 1));
        CHECK(!drive.seen(true, true, false, 0, notice));
        CHECK(drive.due(60'000) && drive.seen(false, !knowsOfSleep, false, 60'000, notice));  // the log hears it at once
        CHECK(notice.at(60'000).empty() && !drive.due(60'200));
        drive.woke();
        CHECK(drive.due(60'200) && drive.seen(true, true, false, 60'200, notice));
        for (int64_t time = 60'200; time < 70'000; time += 100) CHECK(notice.at(time).empty());
    }
}

TEST(a_stick_that_stays_away_is_told_after_a_few_seconds) {
    Notice notice;
    DriveWatch drive;
    for (int64_t time = 0; time < 5000; time += 1000) {
        CHECK(drive.due(time) && drive.seen(false, true, false, time, notice) == (time == 0));
        CHECK(notice.at(time) == (time < 3000 ? "" : drive_notice()));
    }
    CHECK(notice.at(3000 + Notice::shown).empty());  // once
    // Only while it is awake.
    drive.woke();
    for (int64_t time = 20'000; time < 30'000; time += 1000) drive.seen(false, false, false, time, notice);
    CHECK(notice.at(30'000).empty());
    for (int64_t time = 30'000; time < 34'000; time += 1000) {
        CHECK(notice.at(time).empty());
        drive.seen(false, true, false, time, notice);
    }
    CHECK(notice.at(33'000) == drive_notice());
    // It goes at once when the stick is back, but no other text does.
    CHECK(drive.seen(true, true, false, 33'100, notice) && notice.at(33'100).empty());
    notice.say("one", 33'200);
    drive.seen(true, true, false, 34'000, notice);
    CHECK(notice.at(34'000) == "one");
}

// Behind the PSP's keyboard or Wi-Fi window nobody sees it.
TEST(a_missing_stick_is_told_after_the_window_has_closed) {
    Notice notice;
    DriveWatch drive;
    for (int64_t time = 0; time < 20'000; time += 1000) {
        CHECK(drive.seen(false, true, true, time, notice) == (time == 0));  // the log hears it at once
        CHECK(notice.at(time).empty());
    }
    for (int64_t time = 20'000; time < 24'000; time += 1000) {
        CHECK(notice.at(time).empty());
        drive.seen(false, true, false, time, notice);
    }
    CHECK(notice.at(23'000) == drive_notice());
}

TEST_MAIN
