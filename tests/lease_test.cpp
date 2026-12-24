#include "queue_tools.hpp"

using rb::Lease;

namespace {
struct Two {
    MemoryFiles files;
    uint64_t clock = 1'700'000'000;
    Lease app{files, "app", [this] { return clock; }};
    Lease helper{files, "helper", [this] { return clock; }};

    // Tries once a second. Returns the number of tries, or 0 when it never worked.
    int seconds_until_taken(Lease& lease, const std::function<void()>& meanwhile = {}, int limit = 40) {
        for (int i = 1; i <= limit; ++i) {
            ++clock;
            if (meanwhile) meanwhile();
            if (lease.take()) return i;
        }
        return 0;
    }
};
const std::string askFile = data + "/queue.ask";
}  // namespace

TEST(free_or_ours) {
    Two two;
    CHECK(two.app.take() && two.app.renew());
    CHECK(!two.helper.take() && !two.helper.renew());
    CHECK(two.app.take());
    Lease afterCrash(two.files, "app", [&] { return two.clock; });
    CHECK(afterCrash.take());
    afterCrash.give();
    CHECK(two.helper.take());
    CHECK(!two.app.renew());
    two.app.give();
    CHECK(two.helper.renew());
}

TEST(silent_owner_is_replaced) {
    Two two;
    CHECK(two.helper.take());
    const int seconds = two.seconds_until_taken(two.app);
    CHECK(seconds >= 10 && seconds <= 11);
    CHECK(!two.helper.renew());
}

TEST(long_dead_owner_is_replaced_sooner) {
    Two two;
    CHECK(two.helper.take());
    two.clock += 3600;
    const int seconds = two.seconds_until_taken(two.app);
    CHECK(seconds > 1 && seconds <= 7);
}

TEST(living_owner_is_never_replaced) {
    for (const int64_t jump : {0, -100000, 100000}) {
        Two two;
        CHECK(two.helper.take());
        int second = 0;
        CHECK(two.seconds_until_taken(two.app, [&] {
            if (++second == 15) two.clock += static_cast<uint64_t>(jump);
            CHECK(two.helper.renew());
        }) == 0);
    }
}

TEST(kept_every_few_seconds_it_is_never_lost) {
    // The other owner looks each second, just before or just after this one, and the clock jumps once at any second.
    for (const int64_t jump : {0, -100000, -11, -2, 2, 11, 100000}) {
        for (const bool looksFirst : {true, false}) {
            for (int at = 10; at < 16; ++at) {
                Two two;
                CHECK(two.helper.take());
                int second = 0, writes = 0;
                two.files.before = [&](std::string_view call, const std::string&) { writes += call == "write_atomic"; };
                CHECK(two.seconds_until_taken(two.app, [&] {
                    if (++second == at) two.clock += static_cast<uint64_t>(jump);
                    if (looksFirst) CHECK(!two.app.take());
                    CHECK(two.helper.keep());
                }, 30) == 0);
                CHECK(writes <= 12);
            }
        }
    }
}

TEST(kept_after_a_small_jump_back) {
    // And one call to the drive blocks for a second, at any time around the jump.
    for (int64_t jump = -1; jump >= -12; --jump) {
        for (const bool looksFirst : {true, false}) {
            for (int at = 10; at < 16; ++at) {
                for (int blocked = at - 2; blocked < at + 8; ++blocked) {
                    Two two;
                    CHECK(two.helper.take());
                    int second = 0;
                    CHECK(two.seconds_until_taken(two.app, [&] {
                        if (++second == at) two.clock += static_cast<uint64_t>(jump);
                        if (looksFirst) CHECK(!two.app.take());
                        if (second != blocked) CHECK(two.helper.keep());
                    }, 30) == 0);
                }
            }
        }
    }
}

TEST(kept_with_a_slow_drive) {
    // Each write of the lease takes 4 seconds and other calls up to 2, or one of those writes fails and other calls take up to 4.
    for (int failing = 0; failing < 6; ++failing) {
        Two two;
        CHECK(two.helper.take());
        bool looking = false;
        int writes = 0;
        const auto pass = [&](int seconds) {
            looking = true;
            for (int i = 0; i < seconds; ++i) {
                ++two.clock;
                CHECK(!two.app.take());
            }
            looking = false;
        };
        two.files.before = [&](std::string_view call, const std::string& path) {
            if (looking || call != "write_atomic" || path != leaseFile) return;
            if (failing == 0) pass(4);
            else if (++writes == failing) two.files.failAt = two.files.calls + 1;
        };
        for (const int seconds : {1, 1, 6, 1, 1, 1, 1, 0, 2, 2, 1, 1}) {
            CHECK(two.helper.keep());
            pass(failing == 0 ? std::min(seconds, 2) : std::min(seconds, 4));
        }
    }
}

TEST(kept_no_longer_than_it_is_safe) {
    Two two;
    CHECK(two.helper.take());
    two.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == leaseFile) two.files.failAt = two.files.calls + 1;
    };
    int kept = 0;
    while (kept < 20) {
        ++two.clock;
        CHECK(!two.app.take());
        if (!two.helper.keep()) break;
        ++kept;
    }
    CHECK(kept == 7 && !two.helper.keep());
}

TEST(jump_between_two_looks) {
    Two two;
    CHECK(two.helper.take());
    CHECK(!two.app.take());
    for (int i = 0; i < 3; ++i) CHECK(!two.app.take());
    two.clock += 100000;
    CHECK(!two.app.take());
    CHECK(two.helper.renew());
}

TEST(clock_set_back_after_a_crash) {
    Two two;
    CHECK(two.helper.take());
    two.clock -= 1'000'000;
    const int seconds = two.seconds_until_taken(two.app);
    CHECK(seconds >= 10 && seconds <= 12);
}

TEST(owner_that_renews_while_the_clock_stands_still) {
    Two two;
    CHECK(two.helper.take());
    const std::string first = two.files.files[leaseFile].data;
    CHECK(two.helper.renew());
    CHECK(two.files.files[leaseFile].data != first);
}

TEST(damaged_file_locks_nobody_out) {
    for (const std::string text : {"", "x", "helper\t12\n", "helper\t12\t1\theld", "\t1\t1\theld\n", "helper\tx\t1\theld\n"}) {
        Two two;
        two.files.write_atomic(leaseFile, text);
        const int seconds = two.seconds_until_taken(two.app);
        CHECK(seconds > 1 && seconds <= 12);
        two.files.write_atomic(leaseFile, text);
        CHECK(two.app.renew());
    }
}

TEST(asking) {
    Two two;
    CHECK(two.helper.take() && !two.helper.asked());
    two.app.ask();
    CHECK(two.helper.asked() && !two.app.asked());
    CHECK(!two.app.take());
    two.helper.give();
    ++two.clock;
    // The one that gave way doesn't get in first.
    CHECK(!two.helper.take());
    CHECK(two.app.take());
    CHECK(!two.app.asked());
    two.app.give();
    CHECK(two.helper.take() && !two.helper.asked());
}

TEST(asking_and_dying) {
    Two two;
    CHECK(two.helper.take());
    two.app.ask();
    two.helper.give();
    const int seconds = two.seconds_until_taken(two.helper);
    CHECK(seconds >= 10 && seconds <= 12);
    CHECK(!two.helper.asked());
}

TEST(waiting_asker_keeps_its_place) {
    Two two;
    CHECK(two.helper.take());
    two.app.ask();
    for (int i = 0; i < 30; ++i) {
        ++two.clock;
        CHECK(two.helper.renew());
        CHECK(!two.app.take());
    }
    two.helper.give();
    ++two.clock;
    CHECK(!two.helper.take() && two.app.take());
    CHECK(!two.files.files.contains(askFile));
}

TEST(only_the_drive_fails) {
    Two two;
    CHECK(two.helper.take() && !two.app.take() && !two.app.failed());
    two.helper.give();
    // The other owner writes between this one's write and its look at it.
    bool written = false;
    two.files.before = [&](std::string_view call, const std::string& path) {
        if (path != leaseFile) return;
        if (written && call == "read") two.files.files[leaseFile].data = "helper\t1700000000\t9\theld\n";
        written = call == "write_atomic";
    };
    CHECK(!two.app.take() && !two.app.failed());
    two.files.files.erase(leaseFile);
    for (const std::string broken : {"write_atomic", "read"}) {
        written = false;
        two.files.before = [&](std::string_view call, const std::string& path) {
            if (path != leaseFile) return;
            if (call == broken && (written || call == "write_atomic")) two.files.failAt = two.files.calls + 1;
            written = call == "write_atomic";
        };
        CHECK(!two.app.take() && two.app.failed());
    }
    two.files.before = {};
    CHECK(two.app.take() && !two.app.failed());
}

TEST(full_disk) {
    Two two;
    CHECK(two.app.take());
    two.files.space = 0;
    for (int i = 0; i < 7; ++i) {
        ++two.clock;
        CHECK(two.app.renew());
    }
    // From here on somebody else could have it soon.
    ++two.clock;
    CHECK(!two.app.renew());
    CHECK(!two.app.take());
}

TEST_MAIN
