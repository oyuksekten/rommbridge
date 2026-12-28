// The text in the program that tools/update_feed.py looks for. update_tools_test.cpp has the tool.
#include "check.hpp"
#include "rb/romm.hpp"
#include "update_mark.hpp"

#include <string>

TEST(the_mark) {
    static constexpr auto mark = update_mark<[] { return std::array<std::string_view, 4>{"0.2.0", "https://a.invalid/x", "stable", "abc="}; }>();
    CHECK(std::string_view(mark) == "RomMBridge-update-mark\n0.2.0\nhttps://a.invalid/x\nstable\nabc=\n" && mark.text[std::string_view(mark).size()] == 0);
    static constexpr auto own = update_mark<[] { return std::array<std::string_view, 4>{rb::appVersion, "", "", ""}; }>();
    CHECK(std::string_view(own) == "RomMBridge-update-mark\n" + std::string(rb::appVersion) + "\n\n\n\n");
}

TEST_MAIN
