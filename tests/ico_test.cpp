#include "../core/source/ico.hpp"
#include "check.hpp"

#include <cstdint>
#include <string>
#include <vector>

using rb::png_in_ico;

namespace {

std::string little(uint32_t value, int bytes) {
    std::string result;
    for (int i = 0; i < bytes; ++i) result += static_cast<char>(value >> (8 * i));
    return result;
}

struct Entry {
    int width;  // 256 is written as 0
    std::string data;
};
std::string header(uint32_t count, uint32_t type = 1) { return little(0, 2) + little(type, 2) + little(count, 2); }
std::string entry(int width, uint32_t size, uint32_t offset) {
    return little(static_cast<uint32_t>(width), 1) + little(static_cast<uint32_t>(width), 1) + little(0, 2) + little(1, 2) +
           little(32, 2) + little(size, 4) + little(offset, 4);
}
std::string ico(const std::vector<Entry>& entries, uint32_t type = 1) {
    std::string file = header(static_cast<uint32_t>(entries.size()), type), data;
    const size_t start = file.size() + 16 * entries.size();
    for (const Entry& one : entries) {
        file += entry(one.width, static_cast<uint32_t>(one.data.size()), static_cast<uint32_t>(start + data.size()));
        data += one.data;
    }
    return file + data;
}

std::string png(const std::string& text) { return "\x89PNG\r\n\x1a\n" + text; }
Entry bitmap(int width) { return {width, little(40, 4) + std::string(static_cast<size_t>(width) * 8, 'b')}; }

}  // namespace

TEST(png_among_bitmaps) {
    const std::string picture = png("picture");
    CHECK(png_in_ico(ico({{256, picture}, bitmap(48), bitmap(32), bitmap(16)})) == picture);
    std::vector<Entry> nine;
    for (int i = 1; i <= 8; ++i) nine.push_back(bitmap(16 * i));
    nine.push_back({256, picture});
    const std::string file = ico(nine);
    const std::string_view found = png_in_ico(file);
    CHECK(found == picture && found.data() == file.data() + file.size() - picture.size());
}

TEST(largest_png_wins) {
    CHECK(png_in_ico(ico({{32, png("small")}, {256, png("large")}, {255, png("medium")}})) == png("large"));
    CHECK(png_in_ico(ico({{32, png("small")}, {64, png("large")}, {16, png("tiny")}})) == png("large"));
}

TEST(not_an_icon) {
    CHECK(png_in_ico("").empty());
    CHECK(png_in_ico(ico({{256, png("picture")}}, 2)).empty());  // a mouse pointer
    CHECK(png_in_ico(ico({})).empty());
    CHECK(png_in_ico(ico({bitmap(16), bitmap(32)})).empty());
    CHECK(png_in_ico("<!DOCTYPE html><html><body>Sign in</body></html>").empty());
    CHECK(png_in_ico(png("picture")).empty());
}

TEST(lying_directory) {
    const std::string picture = png("picture");
    const auto size = static_cast<uint32_t>(picture.size());
    CHECK(png_in_ico(header(1) + entry(0, size, 22) + picture) == picture);
    CHECK(png_in_ico(header(65535) + entry(0, size, 22) + picture).empty());
    CHECK(png_in_ico(header(1) + entry(0, 0xffffffff, 22) + picture).empty());
    CHECK(png_in_ico(header(1) + entry(0, 0xfffffff0, 0xfffffff0) + picture).empty());
    CHECK(png_in_ico(header(1) + entry(0, size, 0xffffffff) + picture).empty());
    CHECK(png_in_ico(header(1) + entry(0, size + 1, 22) + picture).empty());
    CHECK(png_in_ico(header(1) + entry(0, 4, 22) + picture).empty());
    // The second entry of the directory is itself the start of a PNG, and the first one points there.
    CHECK(png_in_ico(header(2) + entry(0, size, 22) + picture + std::string(16, 'x')).empty());
    // One bad entry doesn't take the good one away.
    CHECK(png_in_ico(header(2) + entry(0, 0xffffffff, 38) + entry(32, size, 38) + picture) == picture);
}

TEST(cut_anywhere) {
    const std::string whole = ico({bitmap(16), {256, png("picture")}, {32, png("small")}});
    CHECK(png_in_ico(whole) == png("picture"));
    // Each in memory of its own, so that the address sanitizer sees a read past the end.
    for (size_t size = 0; size < whole.size(); ++size) {
        const std::vector<char> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size));
        const std::string_view found = png_in_ico({cut.data(), cut.size()});
        CHECK(found.empty() || found == png("picture"));
    }
}

TEST_MAIN
