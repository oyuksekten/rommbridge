#include "../core/source/app_text.hpp"

#include "check.hpp"

#include <cstdio>
#include <random>

namespace {

// As it was made before, with doubles.
std::string number(uint64_t bytes) {
    constexpr const char* units[] = {" B", " KB", " MB", " GB"};
    size_t unit = 0;
    double size = static_cast<double>(bytes);
    for (; unit < 3 && size >= 1024; ++unit) size /= 1024;
    char text[32];
    const double tenths = static_cast<double>(static_cast<uint64_t>(size * 10 + 0.5));
    const bool decimal = tenths < 100 && static_cast<uint64_t>(tenths) % 10 != 0;
    std::snprintf(text, sizeof text, decimal ? "%.1f%s" : "%.0f%s", decimal ? tenths / 10 : size, units[unit]);
    return text;
}
std::string speed(uint64_t bytes) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", static_cast<double>(bytes) / (1 << 20));
    return text;
}

}  // namespace

TEST(sizes_and_speeds_read_as_printf_writes_them) {
    const auto check = [](uint64_t bytes) {
        if (rb::size_text(bytes) != number(bytes)) std::printf("  %llu\n", static_cast<unsigned long long>(bytes));
        CHECK(rb::size_text(bytes) == number(bytes));
        CHECK(rb::decimals(rb::rounded(bytes, 100, 20), 2) == speed(bytes));
    };
    // The middle between two numbers, and its neighbours.
    for (int shift = 0; shift <= 40; ++shift)
        for (uint64_t eighths = 1; eighths < 200; ++eighths)
            for (int by = -1; by <= 1; ++by) check(((eighths << shift) >> 3) + static_cast<uint64_t>(shift < 4 && by < 0 ? 0 : by));
    std::mt19937_64 random(7);
    for (int i = 0; i < 200'000; ++i) check(random() >> (18 + i % 46));
}

TEST_MAIN
