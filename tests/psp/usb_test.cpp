// When an update must not write to the memory stick because a PC may have it.
#include "check.hpp"
#include "usb.hpp"

#include <string>
#include <utility>
#include <vector>

using rb::UsbNow;

TEST(usb_answers) {
    constexpr int error = static_cast<int>(0x80000001), started = 1, stopped = 2;
    CHECK(usb_now({0, stopped, error}) == UsbNow::Off && usb_now({0x20, started, stopped}) == UsbNow::Off);
    CHECK(usb_now({0x200, started, error}) == UsbNow::On && usb_now({0x222, started, started}) == UsbNow::On);
    CHECK(usb_now({0, stopped, started}) == UsbNow::On && usb_now({error, error, started}) == UsbNow::On);
    CHECK(usb_now({error, stopped, error}) == UsbNow::Off);
    CHECK(usb_now({error, started, error}) == UsbNow::Unknown && usb_now({error, error, error}) == UsbNow::Unknown);
}

TEST(the_log_has_the_numbers_once) {
    std::vector<std::pair<std::string, long long>> lines;
    UsbLog told;
    const auto log = [&](const char* what, long long value) { lines.emplace_back(what, value); };
    CHECK(told.note({0, 2, 2}, log) == UsbNow::Off && lines.empty());
    const UsbAnswers bad{static_cast<int>(0x8002013a), static_cast<int>(0x8002013b), static_cast<int>(0x8002013c)};
    for (int i = 0; i < 3; ++i) CHECK(told.note(bad, log) == UsbNow::Unknown);
    CHECK(lines.size() == 3 && lines[0].second == bad.state && lines[1].second == bad.bus && lines[2].second == bad.storage);
}

TEST_MAIN
