// The home menu's moving icon and background (psp/app.mk puts them into EBOOT.PBP; tools/psp_menu makes them). Only a PSP can
// say that they play: here, that they are there and are what its menu takes.
#include "check.hpp"

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>

namespace {

std::string file(const char* path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

uint32_t big(const std::string& data, size_t at) {
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) value = value << 8 | static_cast<unsigned char>(data.at(at + i));
    return value;
}

}  // namespace

TEST(background_is_a_png_of_the_screens_size) {
    const std::string picture = file("psp/assets/PIC1.PNG");
    CHECK(picture.starts_with("\x89PNG\r\n\x1a\n"));
    CHECK(picture.size() > 24 && big(picture, 16) == 480 && big(picture, 20) == 272);
}

TEST(moving_icon_is_a_small_psmf) {
    const std::string movie = file("psp/assets/ICON1.PMF");
    CHECK(movie.starts_with("PSMF0014"));
    CHECK(movie.size() < 500 * 1024);
}

TEST_MAIN
