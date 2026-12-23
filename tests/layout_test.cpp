#include "check.hpp"
#include "layout.hpp"

using namespace layout;
using rb::Row;
using Lines = std::vector<std::string>;

namespace {

// Each character is half as wide as the font size.
int half(int size, std::string_view text) {
    int count = 0;
    for (const char c : text) count += (c & 0xC0) != 0x80;
    return count * size / 2;
}

}  // namespace

TEST(fits_or_ends_with_an_ellipsis) {
    CHECK(fit(half, 20, 100, "0123456789") == "0123456789");
    CHECK(fit(half, 20, 100, "0123456789a") == "012345678\u2026");
    CHECK(fit(half, 20, 50, "\u00e9\u00e9\u00e9\u00e9\u00e9\u00e9") == "\u00e9\u00e9\u00e9\u00e9\u2026");
    CHECK(fit(half, 20, 100, "01234 6789 ab") == "01234 678\u2026" && fit(half, 20, 70, "01234 6789") == "01234\u2026");
    CHECK(fit(half, 20, 5, "abc").empty() && fit(half, 20, 0, "").empty());
}

TEST(wraps_between_words) {
    CHECK((wrap(half, 20, 100, 3, "one two three four") == Lines{"one two", "three four"}));
    CHECK((wrap(half, 20, 100, 2, "one two three four five") == Lines{"one two", "three fou\u2026"}));
    CHECK((wrap(half, 20, 100, 3, "0123456789abcde f") == Lines{"0123456789", "abcde f"}));
    CHECK((wrap(half, 20, 100, 9, "a\n\nb") == Lines{"a", "", "b"}));
    CHECK(wrap(half, 20, 100, 3, "").empty());
    CHECK((wrap(half, 20, 100, 9, "/dev_hdd0/ROMS/snes") == Lines{"/dev_hdd0/", "ROMS/snes"}));
    CHECK(wrap(half, 20, 5, 2, "abc").size() <= 2);  // not even one character fits
}

TEST(rows) {
    const RowText plain = lay_out(half, {"Text", "1 GB"}, 600);
    CHECK(plain.beside && plain.height == 44 && 12 * plain.height <= contentBottom - contentTop);
    const RowText notes = lay_out(half, {.text = "Text", .detail = "43%", .note = "Start it from the menu", .percent = 43}, 600);
    CHECK(notes.height == 44 + smallLine + progressHeight);
    // A long reason goes below the name, and all of it can be read.
    const RowText reason = lay_out(half, {"file.rar", std::string(100, 'x')}, 600);
    CHECK(!reason.beside && reason.detail.size() == 2 && reason.height == 44 + 2 * smallLine);
    // A long name leaves room for a short detail.
    const RowText name = lay_out(half, {std::string(80, 'n'), "1.2 GB"}, 600);
    CHECK(name.beside && name.text.size() == 2 && half(textSize, name.text[0]) <= 600 - 60 - 24);
    const RowText ticked = lay_out(half, {.text = std::string(54, 'n'), .tick = rb::Tick::On}, 600);
    CHECK(ticked.text.size() == 2);
}

TEST(list_follows_the_cursor) {
    std::vector<Row> list(12, Row{"x"});
    const std::vector<int> heights(12, 50);
    CHECK(first_row(list, heights, 0, 0, 200) == 0 && first_row(list, heights, 3, 0, 200) == 0);
    CHECK(first_row(list, heights, 4, 0, 200) == 1 && first_row(list, heights, 11, 1, 200) == 8);
    CHECK(first_row(list, heights, 9, 8, 200) == 8 && first_row(list, heights, 7, 8, 200) == 7);
    CHECK(first_row(list, heights, 5, 99, 1000) == 0 && first_row(list, heights, -1, 3, 200) == 0);
    CHECK(rows_that_fit(heights, 8, 200) == 4 && rows_that_fit(heights, 10, 200) == 2);
    list[0].heading = true;  // the cursor can't get there, so it comes along
    CHECK(first_row(list, heights, 1, 5, 200) == 0);
    CHECK(first_row(list, {50, 500, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50}, 1, 0, 200) == 1);  // higher than the screen
    CHECK(rows_that_fit({500}, 0, 200) == 1);
    CHECK(first_row({}, {}, 0, 0, 200) == 0);
}

TEST(grid_stays_on_the_screen) {
    for (int i = 0; i < rb::gamesPerPage; ++i) {
        const Rect cell = grid_cell(i);
        CHECK(cell.x >= left && cell.x + cell.w <= right && cell.y >= contentTop - 10 && cell.y + cell.h <= contentBottom - 50);
        CHECK(cell.w == coverBoxWidth && cell.h == coverBoxHeight);
        for (int j = 0; j < i; ++j) {
            const Rect other = grid_cell(j);
            CHECK(other.x + other.w + 12 <= cell.x || cell.x + cell.w + 12 <= other.x || other.y + other.h + 10 <= cell.y);
        }
    }
    const Rect inner = centred({10, 20, 100, 200}, 50, 100);
    CHECK(inner.x == 35 && inner.y == 70 && inner.w == 50 && inner.h == 100);
}

TEST(thumb) {
    CHECK(scroll_thumb(0, 12, 12, 500).height == 0);
    const Thumb top = scroll_thumb(0, 10, 100, 500), end = scroll_thumb(90, 10, 100, 500);
    CHECK(top.y == 0 && top.height == 50 && end.y == 450);
    const Thumb many = scroll_thumb(9990, 10, 10000, 500);
    CHECK(many.height >= 24 && many.y + many.height <= 500);
}

TEST_MAIN
