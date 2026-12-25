#include "check.hpp"
#include "lookup.hpp"

namespace {

// A console whose answer comes in the try `good`. 0 is never. The others take `each` ms, and say to ask again or not.
struct Console {
    int good = 0;
    int64_t each = 1000;
    bool again = true;
    int stopIn = 0;  // stop is set during this try

    std::atomic<bool> stop{false};
    int tries = 0, answer = 0;
    int64_t clock = 5000;
    bool look() {
        return look_up_in_tries(
                   stop,
                   [this]() -> int* {
                       ++tries;
                       if (tries == stopIn) stop = true;
                       if (tries == good) return &answer;
                       clock += each;
                       return nullptr;
                   },
                   [this] { return again; }, [this] { return clock; }) == &answer;
    }
};

}  // namespace

TEST(lookup_found_at_once) {
    Console console{.good = 1};
    CHECK(console.look() && console.tries == 1);
}

TEST(lookup_found_later) {
    Console console{.good = 4};
    CHECK(console.look() && console.tries == 4);
}

TEST(lookup_of_a_silent_server_ends) {
    Console console;
    CHECK(!console.look() && console.tries == 10);
    CHECK(console.clock - 5000 == lookupMilliseconds);
}

TEST(lookup_ends_after_10_seconds_however_long_a_try_takes) {
    Console two{.each = 2000};  // two DNS servers
    CHECK(!two.look() && two.tries == 5);
    Console slow{.each = 31000};  // the console ignored the 1 s setting
    CHECK(!slow.look() && slow.tries == 1);
    Console between{.each = 6000};
    CHECK(!between.look() && between.tries == 2);
}

TEST(lookup_with_a_clear_answer_is_not_repeated) {
    Console none{.each = 1500, .again = false};  // no such name
    CHECK(!none.look() && none.tries == 1);
    Console quick{.each = 20};  // the server has a problem, or the console has no network
    CHECK(!quick.look() && quick.tries == 1);
}

TEST(lookup_ends_at_the_next_try_after_a_stop) {
    Console console{.stopIn = 3};
    CHECK(!console.look() && console.tries == 3);
    Console before{.good = 1};
    before.stop = true;
    CHECK(!before.look() && before.tries == 0);
    Console found{.good = 2, .stopIn = 2};  // Http looks at stop itself
    CHECK(found.look() && found.tries == 2);
}

TEST_MAIN
