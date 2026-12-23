// Decodes and scales a cover for the PSP download test, and says what that took.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

struct CoverCost {
    std::string error;  // empty when it worked
    int width = 0, height = 0;
    int64_t decoding = 0, scaling = 0;  // microseconds
    size_t most = 0;                    // bytes that stb_image held at once, without the file
};
CoverCost measure_cover(std::string_view file, int width, int height);
