// When an update must not write to the memory stick because a PC may have it.
#include "check.hpp"
#include "usb.hpp"

TEST(usb_answers) {
    constexpr int error = static_cast<int>(0x80000001), started = 1, stopped = 2;
    CHECK(!usb_may_be_on({0, stopped, error}) && !usb_may_be_on({0x20, started, stopped}));
    CHECK(usb_may_be_on({0x200, started, error}) && usb_may_be_on({0x222, started, started}));
    CHECK(usb_may_be_on({0, stopped, started}));
    CHECK(!usb_may_be_on({error, stopped, error}));
    CHECK(usb_may_be_on({error, started, error}) && usb_may_be_on({error, error, error}));
}

TEST_MAIN
