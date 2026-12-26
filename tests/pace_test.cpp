// How long it still takes, from what came in the last minutes.
#include "check.hpp"
#include "../core/source/pace.hpp"

using rb::Pace;

namespace {

// Something that has a thousand parts.
struct Work {
    Pace pace;
    size_t came = 0, all = 10'000;
    // each: so many of them come every `every` seconds.
    void go(int seconds, size_t each, int every = 1) {
        for (int i = 1; i <= seconds; ++i) {
            if (i % every == 0) came += each;
            pace.second(1, came, all - came, true);
        }
    }
    void wait(int seconds) {
        for (int i = 0; i < seconds; ++i) pace.second(1, came, all - came, false);
    }
};

}  // namespace

TEST(nothing_is_said_until_there_is_enough) {
    Work work;
    CHECK(!work.pace.left() && work.pace.per_hour() == 0);
    work.go(30, 2);  // the first call only says where it begins
    CHECK(!work.pace.left() && work.pace.per_hour() == 0);
    work.go(1, 2);
    CHECK(work.pace.left() && work.pace.per_hour() == 7200);
    // Few of them: it takes longer until that says something.
    Work slow;
    slow.go(100, 1, 20);
    CHECK(!slow.pace.left());
    slow.go(100, 1, 20);
    CHECK(slow.pace.left() && slow.pace.per_hour() >= 160 && slow.pace.per_hour() <= 200);
}

// It counts down second by second, although they come in heaps.
TEST(it_does_not_jump) {
    Work work;
    work.go(60, 25, 5);
    uint64_t before = *work.pace.left();
    CHECK(before > 1700 && before < 2100);
    int jumps = 0;
    for (int i = 0; i < 300; ++i) {
        work.go(1, i % 5 == 4 ? 25 : 0);
        const uint64_t now = *work.pace.left();
        jumps += now + 1 != before;
        before = now;
    }
    CHECK(jumps <= 2);
}

// The start doesn't count once it is some minutes ago.
TEST(only_the_last_minutes_count) {
    Work work;
    work.go(600, 1);
    CHECK(work.pace.per_hour() == 3600);
    work.go(200, 4);
    CHECK(work.pace.per_hour() == 4 * 3600);
    const uint64_t right = (work.all - work.came) / 4, said = *work.pace.left();
    CHECK(said + right / 8 + 60 > right && said < right + right / 8 + 60);
}

TEST(a_wait_does_not_count) {
    Work work;
    work.go(60, 2);
    const auto left = work.pace.left();
    work.wait(3600);
    CHECK(work.pace.left() == left && work.pace.per_hour() == 7200);
    work.go(1, 2);
    CHECK(work.pace.left() && *work.pace.left() + 5 > *left && work.pace.per_hour() == 7200);
    // The same when the console has slept.
    work.pace.second(5000, work.came, work.all - work.came, true);
    CHECK(work.pace.per_hour() == 7200);
}

TEST(when_nothing_comes_any_more) {
    Work work;
    work.go(60, 2);
    work.go(179, 0);
    CHECK(work.pace.left());
    work.go(5, 0);
    CHECK(!work.pace.left() && work.pace.per_hour() == 0);
}

TEST(another_run_begins_anew) {
    Work work;
    work.go(60, 2);
    work.came = 0;
    work.go(5, 2);
    CHECK(!work.pace.left());
    work.go(60, 2);
    CHECK(work.pace.left());
    work.pace.forget();
    CHECK(!work.pace.left() && work.pace.per_hour() == 0);
}

TEST(the_time_for_a_question) {
    CHECK(!rb::seconds_for(100, 0));
    CHECK(rb::seconds_for(0, 10) == 0u && rb::seconds_for(5640, 5640) == 3600u && rb::seconds_for(1, 7200) == 1u);
    CHECK(rb::seconds_for(1'000'000, 1) == 3'600'000'000u);
}

TEST_MAIN
