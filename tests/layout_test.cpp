#include "../core/source/library.hpp"
#include "check.hpp"
#include "layout.hpp"
#include "look.hpp"

#include <algorithm>
#include <cmath>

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
    const RowText notes = lay_out(half, {.text = "Text", .detail = "43%", .note = "Start it from the menu"}, 600);
    CHECK(notes.height == 44 + smallLine);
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
    // Both answers of a question.
    CHECK(first_row(list, heights, 10, 0, 200, 2) == 8 && first_row(list, heights, 9, 0, 200, 2) == 6);
    CHECK(first_row(list, heights, 10, 0, 1000, 2) == 0 && first_row(list, heights, 11, 8, 200, 2) == 8);
    CHECK(rows_that_fit(heights, 8, 200) == 4 && rows_that_fit(heights, 10, 200) == 2);
    list[0].kind = rb::RowKind::Heading;  // the cursor can't get there, so it comes along
    CHECK(first_row(list, heights, 1, 5, 200) == 0);
    CHECK(first_row(list, {50, 500, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50}, 1, 0, 200) == 1);  // higher than the screen
    CHECK(rows_that_fit({500}, 0, 200) == 1);
    CHECK(first_row({}, {}, 0, 0, 200) == 0);
}

namespace {
bool apart(const Rect& a, const Rect& b) {
    return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}
bool same(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
}  // namespace

TEST(covers_in_the_library) {
    CHECK(coverColumns == rb::coverShape.columns);
    CHECK(same(cover_cell(0), {304, 92, 154, 208}) && same(cover_cell(6), {476, 318, 154, 208}) && cover_cell(10).y == 544);
    for (int i = 0; i < rb::gamesShown; ++i) {
        const Rect cell = cover_cell(i);
        constexpr int frame = 4;
        const Rect framed = {cell.x - frame, cell.y - frame, cell.w + 2 * frame, cell.h + 2 * frame};
        CHECK(framed.x >= gridArea.x && framed.x + framed.w <= gridArea.x + gridArea.w && framed.y >= gridArea.y);
        CHECK(i >= 10 || framed.y + framed.h <= gridArea.y + gridArea.h);
        for (int j = 0; j < i; ++j) {
            const Rect other = cover_cell(j);
            CHECK(apart(framed, other));
        }
    }
    CHECK(gridArea.x >= sideWidth && gridArea.y + gridArea.h <= nameY && mainLeft + mainWidth == right);
    const Rect inner = centred({10, 20, 100, 200}, 50, 100);
    CHECK(inner.x == 35 && inner.y == 70 && inner.w == 50 && inner.h == 100);
}

TEST(tiles_of_consoles) {
    CHECK(same(tile(0), {304, 152, 217, 148}) && same(tile(5), {537, 314, 217, 148}));
    const Rect last = tile(rb::tilesShown - 1);
    CHECK(last.x + last.w == right && last.y + last.h == 624 && last.y + last.h < barY);
    for (int i = 0; i < rb::tilesShown; ++i) {
        const Rect box = tile(i), icon = tile_icon(box, 1), smaller = tile_icon(box, 2);
        CHECK(icon.w == 74 && icon.h == 74 && smaller.w == 58 && smaller.h == 58);
        for (const Rect& at : {icon, smaller}) {
            const int before = at.x - box.x, after = box.x + box.w - at.x - at.w;
            CHECK(at.y == box.y + 10 && (before == after || before + 1 == after));
        }
        for (int j = 0; j < i; ++j) CHECK(apart(box, tile(j)));
    }
}

TEST(row_above_the_consoles) {
    for (int i = 0; i < 3; ++i) {
        const Rect box = shelf_button(i);
        CHECK(box.y == contentTop && box.y + box.h + 8 <= tile(0).y);  // both can have the cursor's frame
        CHECK(i == 0 || box.x >= shelf_button(i - 1).x + shelf_button(i - 1).w + 8);
    }
    CHECK(shelf_button(0).x == mainLeft && shelf_button(2).x + shelf_button(2).w <= right && shelf_button(2).x + shelf_button(2).w > right - 4);
}

TEST(names_on_tiles) {
    constexpr int countHeight = 23;
    const int height = tile(0).h;
    const TileName one = tile_name(half, "PSX", true);
    CHECK(one.lines.size() == 1 && one.y >= 10 + 74 && one.y + one.step + countHeight <= height - 8);
    const TileName two = tile_name(half, "Nintendo Entertainment System", true);
    CHECK(two.lines.size() == 2 && two.y == 72 && two.y + 2 * two.step + countHeight <= height - 8);
    const TileName alone = tile_name(half, "Nintendo Entertainment System", false);
    CHECK(alone.size == one.size && alone.y > 8 && alone.y + static_cast<int>(alone.lines.size()) * alone.step + countHeight < height - 8);
    CHECK(one.size < 22 && two.size < 22);  // from 22 on the letters are bold
    CHECK(tile_name(half, std::string(200, 'x'), true).lines.size() == 2 && tile_name(half, std::string(200, 'x'), false).lines.size() == 3);
}

TEST(menu_at_the_left) {
    // Its left end is outside the screen by the radius of its corners, so it has no gap and no round corner there.
    CHECK(same(menu_item(1), {-8, 126, 272, 42}) && menu_item(0).y >= logo.y + logo.h);
    CHECK(same(logo, {48, 31, 40, 40}));
    CHECK(menu_item(0).x + menu_item(0).w < sideWidth && apart(menu_item(0), menu_item(1)));
    CHECK(menu_item(9).y + menu_item(9).h < whoY);  // there is room for more
}

TEST(page_of_a_game) {
    CHECK(same(bigCover, {304, 92, 330, 446}) && gameTextLeft == 670 && gameTextWidth == 550);
}

TEST(facts_scroll_along) {
    std::vector<Row> list(12, Row{"x"});
    list[0].kind = list[1].kind = rb::RowKind::Fact;
    CHECK(first_row(list, std::vector<int>(12, 50), 2, 5, 200) == 0);
    list[0].kind = rb::RowKind::Button;
    CHECK(first_row(list, std::vector<int>(12, 50), 2, 5, 200) == 1);
}

TEST(facts_beside_their_names) {
    const FactText one = lay_out_fact(half, {.text = "Console", .detail = "PlayStation 3", .kind = rb::RowKind::Fact}, gameTextWidth);
    CHECK(one.value == Lines{"PlayStation 3"} && one.note.empty() && one.height >= textLine);
    const FactText two = lay_out_fact(half, {.text = "Goes to", .detail = "/dev_hdd0/packages", .note = std::string(60, 'n'), .kind = rb::RowKind::Fact},
                                      gameTextWidth);
    CHECK(two.note.size() == 2 && two.height == one.height + 2 * smallLine);
    for (const std::string& text : two.note) CHECK(half(smallSize, text) <= gameTextWidth - factName);
    CHECK(buttonRow >= buttonHeight + 2 * buttonFrame && factSize < 22);  // from 22 on the letters are bold
}

TEST(rows_of_downloads) {
    const DownloadRow row = download_row(100, 92);
    CHECK(same(row.box, {300, 100, 920, 92}) && same(row.cover, {316, 110, 54, 72}));
    CHECK(row.text.x == 392 && row.text.x + row.text.w == 1204 && row.text.w == downloadWidth);
    CHECK(row.text.y >= row.box.y && row.text.y + row.text.h <= row.box.y + row.box.h);
    CHECK(contentTop + 5 * (92 + downloadGap) - downloadGap < contentBottom && contentBottom < 640);
    CHECK(download_row(100, 200).box.h == 200 && download_row(100, 200).cover.h == 72);
}

TEST(texts_of_downloads) {
    const DownloadText waiting = lay_out_download(half, {"Garden Heist", "Waiting, 7.4 GB"}, downloadWidth);
    CHECK(waiting.name == "Garden Heist" && waiting.status == Lines{"Waiting, 7.4 GB"} && waiting.height == 92);
    CHECK(lay_out_download(half, {.text = "A", .detail = "1.1 of 2.9 GB, 38%", .percent = 38}, downloadWidth).height == 92);
    const DownloadText ready = lay_out_download(half, {.text = "A", .detail = "Ready, 2.1 MB", .note = "Open it."}, downloadWidth);
    CHECK(ready.status == Lines{"Ready, 2.1 MB"} && ready.note == Lines{"Open it."} && ready.height > 92);  // below it
    const DownloadText longer = lay_out_download(half, {.text = "A", .detail = std::string(70, 'd'), .note = std::string(70, 'n')}, downloadWidth);
    CHECK(longer.status.size() == 1 && longer.note.size() == 1 && longer.height > 92);
    CHECK(lay_out_download(half, {std::string(200, 'n'), "1 GB"}, downloadWidth).name.ends_with("\u2026"));
    const DownloadText files = lay_out_download(half, {.text = "A", .detail = "1 of 3 GB", .percent = 33, .files = {{"a", "1 GB"}, {"b", "2 GB"}}}, downloadWidth);
    const DownloadText more = lay_out_download(half, {.text = "A", .detail = "1 of 3 GB", .percent = 33, .files = {{"a", ""}, {"b", ""}, {"c", ""}}}, downloadWidth);
    CHECK(files.height >= 90 + 2 * fileLine && more.height == files.height + fileLine);
}

TEST(two_bars_of_a_running_download) {
    const std::string package = "UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP-A0100-V0100.pkg", name(200, 'n');
    const Row first{.text = name, .detail = "about 14 min left", .steady = true, .percent = 30,
                    .step = {"Downloading, file 1 of 2", "2.9 of 7 GB, 7.9 MB/s", 41, package, "Then: 1 more file, check"}};
    const std::vector<rb::JobStep> steps = {first.step,
                                         {"Downloading, file 10 of 12", "1023.9 of 1023.9 GB, Waiting for the server", 41, name, "Then: 1 more file, check, unpack"},
                                         {"Checking", "3.5 of 7 GB, 60 MB/s", 50, package, ""},
                                         {"Unpacking", "0%", 0, "", ""}};
    for (const int width : {downloadWidth, gameTextWidth}) {
        const DownloadText text = lay_out_download(half, first, width);
        CHECK(text.height == 195 && text.status.empty() && text.note.empty());
        for (const rb::JobStep& step : steps)
            for (const std::string time : {"", "less than a minute left", "about 23 h 59 min left"}) {
                Row row = first;
                row.step = step;
                row.detail = time;
                const DownloadText now = lay_out_download(half, row, width);
                CHECK(now.height == text.height && now.name == text.name);  // the list doesn't jump
                CHECK(half(downloadNameSize, now.name) + half(smallSize, time) < width);
                CHECK(!now.step.empty() && half(smallSize, now.step) + half(smallSize, step.detail) < width);
                CHECK(half(smallSize, now.file) <= width && half(thenSize, now.then) <= width);
            }
    }
    // Three others beside it.
    CHECK(contentTop + 195 + downloadGap + 3 * (92 + downloadGap) - downloadGap < contentBottom);
}

TEST(a_changing_number_never_changes_a_row) {
    const std::string package = "UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.pkg";
    for (const int width : {downloadWidth, gameTextWidth}) {
        for (const std::string& name : {package, std::string("a.pkg"), std::string(300, 'n')}) {
            Row checking{.text = "A", .before = name, .steady = true, .percent = 9};
            const auto laid = [&](const std::string& detail) {
                checking.detail = detail;
                return lay_out_download(half, checking, width);
            };
            for (const std::string detail : {"Checking, 9%", "Checking, 100%", "Checking, 45%, less than a minute left"}) {
                const DownloadText text = laid(detail);
                CHECK(text.status.size() == 1 && text.height == 92);
                CHECK(text.status.at(0).ends_with(": " + detail) && half(smallSize, text.status.at(0)) <= width);
                CHECK(text.status.at(0).starts_with(name.substr(0, 4)));
            }
        }
        CHECK(lay_out_download(half, {.text = "A", .detail = "Checking, 9%", .before = "a.pkg", .steady = true}, width).status ==
              Lines{"a.pkg: Checking, 9%"});
        // The longest that a download can say.
        const Row row{.text = "A", .detail = "1023.9 of 1023.9 GB, 100%, 1023.9 KB/s, less than a minute left", .steady = true, .percent = 99};
        const DownloadText text = lay_out_download(half, row, width);
        CHECK(text.status.size() == 1 && text.height == 92 && half(smallSize, text.status.at(0)) <= width);
    }
    // No room at all for the name.
    const Row row{.text = "A", .detail = std::string(54, 'd'), .before = package, .steady = true};
    CHECK(lay_out_download(half, row, gameTextWidth).status == Lines{std::string(54, 'd')});
}

TEST(a_list_that_slides_keeps_its_place) {
    // The View's window went from row 3 to row 5 of the list, and the screen begins at row 7 as before.
    CHECK(row_after_sliding(4, 3, 5) == 2 && row_after_sliding(2, 5, 3) == 4);
    CHECK(row_after_sliding(1, 3, 9) == 0);
}

TEST(letters_beside_the_covers) {
    CHECK(same(letter_box(0), {1194, 92, 26, 19}));
    CHECK(letter_box(26).y + letter_box(26).h == 605);
    for (int i = 0; i < 27; ++i) CHECK(apart(letter_box(i), gridArea) && letter_box(i).x + letter_box(i).w <= right);
}

TEST(letters_run_the_way_of_the_list) {
    std::string down, up;
    for (int i = 0; i < 27; ++i) {
        down += letter_in(i, false);
        up += letter_in(i, true);
    }
    CHECK(down == "#ABCDEFGHIJKLMNOPQRSTUVWXYZ" && up == "ZYXWVUTSRQPONMLKJIHGFEDCBA#");
}

TEST(rows_of_games) {
    CHECK(listRows == rb::listShape.shown && listRows == rb::listShape.page());
    for (int i = 0; i < listRows; ++i) {
        const Rect row = list_row(i), framed = {row.x - listFrame, row.y - listFrame, row.w + 2 * listFrame, row.h + 2 * listFrame};
        CHECK(same(row, {304, 92 + 62 * i, 842, 56}));
        CHECK(framed.x >= sideWidth && framed.y + framed.h <= nameY);
        for (int letter = 0; letter < 27; ++letter) CHECK(apart(framed, letter_box(letter)));
        for (int j = 0; j < i; ++j) CHECK(apart(framed, list_row(j)));
        const GameLine line = game_line(row);
        CHECK(same(line.cover, {311, row.y + 4, 36, 48}) && same(line.tick, {1104, row.y + 14, 28, 28}));
        CHECK(line.name == 362 && line.stateEnd == 976 && line.sizeEnd == 1086);
        CHECK(line.sizeEnd - half(smallSize, "1023.9 MB") > line.stateEnd && line.sizeEnd < line.tick.x);
        CHECK(line.name + game_name_width(false) <= line.stateEnd && line.name + game_name_width(true) < line.stateEnd - widestState);
    }
    CHECK(list_row(7).y + list_row(7).h == 582 && nameY < barY);
}

TEST(notices) {
    CHECK(same(notice_box(left, false), {60, 576, 1160, 48}) && same(notice_box(mainLeft, true), {304, 588, 842, 48}));
    const Rect box = notice_box(mainLeft, true), row = list_row(listRows - 1);
    CHECK(box.y >= row.y + row.h + listFrame && box.y + box.h < barY);
    for (int letter = 0; letter < 27; ++letter) CHECK(apart(box, letter_box(letter)));
}

TEST(covers_nearest_to_the_cursor) {
    CHECK((nearest_cells(6, 12) == std::vector{6, 5, 7, 8, 9, 1, 11, 0, 2, 10, 3, 4}));
    CHECK((nearest_cells(0, 3) == std::vector{0, 1, 2}) && nearest_cells(-1, 2).size() == 2 && nearest_cells(-1, 0).empty());
    CHECK((nearest_cells(5, 8, rb::tileColumns) == std::vector{5, 4, 6, 7, 1, 0, 2, 3}));
}

TEST(bar_leaves_out_hints) {
    using rb::Key;
    const Hints all = {{Key::Ok, ""}, {Key::ChangeView, ""}, {Key::Sort, ""}, {Key::Next, ""}, {Key::NextLetter, ""},
                       {Key::Downloads, ""}, {Key::Back, ""}};
    const auto hints = [&](int room) {
        std::vector<Key> keys;
        for (const auto& [key, text] : hints_that_fit(all, [](const auto&) { return 100; }, room)) keys.push_back(key);
        return keys;
    };
    CHECK(hints(700).size() == 7);
    CHECK((hints(699) == std::vector{Key::Ok, Key::ChangeView, Key::Sort, Key::Next, Key::Downloads, Key::Back}));
    CHECK((hints(599) == std::vector{Key::Ok, Key::ChangeView, Key::Sort, Key::Downloads, Key::Back}));
    CHECK((hints(499) == std::vector{Key::Ok, Key::ChangeView, Key::Downloads, Key::Back}));
    CHECK((hints(399) == std::vector{Key::Ok, Key::Downloads, Key::Back}));
    CHECK(hints(100).size() == 3);  // the others always stay
}

TEST(files_that_may_go) {
    const auto place = layout::room_row(200, 80);
    CHECK(place.box.y == 200 && place.box.h == 80 && place.box.x > layout::sideWidth && place.box.x + place.box.w <= 1280 - 40);
    CHECK(place.tick.x > place.box.x && place.tick.x + place.tick.w < place.text && place.sizeEnd < place.box.x + place.box.w);
    CHECK(place.tick.y - 200 == 280 - (place.tick.y + place.tick.h));
    // A name of any length ends before the size, in one line. The note can have two.
    rb::Row row{.text = std::string(300, 'w'), .detail = "1,023 MB", .note = "Package, not installed. Can be downloaded again.", .tick = rb::Tick::Off};
    const layout::RoomText text = layout::lay_out_room(half, row);
    CHECK(place.text + half(layout::downloadNameSize, text.name) + 20 <= place.sizeEnd - half(layout::smallSize, row.detail));
    CHECK(text.name.find("\u2026") != text.name.npos && text.note.size() == 1 && text.height >= 72);
    // Names that differ only at the end still do when they are cut, and no character is cut in two.
    for (const std::string& filler : {std::string("Paper Boat "), std::string("Cr\u00e8me \u6e2f "), std::string("\u6e2f\u6e2f\u6e2f")})
        for (int shift = 0; shift < 4; ++shift) {
            std::string name(static_cast<size_t>(shift), 'x');
            while (name.size() < 150) name += filler;
            const std::string one = layout::lay_out_room(half, {.text = name + " (Europe) (Disc 1).iso", .detail = "1,023 MB"}).name;
            const std::string two = layout::lay_out_room(half, {.text = name + " (Europe) (Disc 2).iso", .detail = "1,023 MB"}).name;
            CHECK(one != two && one.starts_with(name.substr(0, 10)) && one.ends_with("(Disc 1).iso") && two.ends_with("(Disc 2).iso"));
            const size_t cut = one.find("\u2026");
            CHECK(cut != one.npos && name.starts_with(one.substr(0, cut)) && (one[cut + 3] & 0xC0) != 0x80 && (name[cut] & 0xC0) != 0x80);
            CHECK(place.text + half(layout::downloadNameSize, one) + 20 <= place.sizeEnd - half(layout::smallSize, "1,023 MB"));
        }
    CHECK(layout::lay_out_room(half, {.text = "Short.iso", .detail = "1 MB"}).name == "Short.iso");
    row.note += " " + std::string(40, 'a') + " " + std::string(40, 'b');
    const layout::RoomText two = layout::lay_out_room(half, row);
    CHECK(two.note.size() == 2 && two.height == text.height + layout::smallLine);
    for (const std::string& line : two.note) CHECK(place.text + half(layout::smallSize, line) + 20 <= place.sizeEnd - half(layout::smallSize, row.detail));
    // The bar is below the rows and above the page's end.
    CHECK(layout::roomRowsBottom < layout::spaceText && layout::spaceText + layout::textLine <= layout::spaceBar.y);
    CHECK(layout::spaceBar.y + layout::spaceBar.h <= layout::contentBottom && layout::spaceBar.x == layout::mainLeft);
}

TEST(card_over_a_page) {
    const RowText row = lay_out(half, {.text = "Release date", .tick = rb::Tick::Off}, cardTextWidth);
    CHECK(row.text.size() == 1);
    for (const int rows : {1, 6, 10}) {
        const Rect card = card_box(rows * row.height);
        CHECK(card.x + card.w / 2 == 640 && card.x > left && card.x + card.w < right && card.y > 20 && card.y + card.h < barY - 20);
        // The frame of the chosen row stays inside.
        CHECK(cardPadding + cardTextWidth + cardPadding == card.w && cardPadding > 16);
        CHECK(cardPadding + cardTitle + rows * row.height + cardPadding == card.h);
    }
}

TEST(thumb) {
    CHECK(scroll_thumb(0, 12, 12, 500).height == 0);
    const Thumb top = scroll_thumb(0, 10, 100, 500), end = scroll_thumb(90, 10, 100, 500);
    CHECK(top.y == 0 && top.height == 50 && end.y == 450);
    const Thumb many = scroll_thumb(9990, 10, 10000, 500);
    CHECK(many.height >= 24 && many.y + many.height <= 500);
}

namespace {
double light(sb::gfx::Color color) {
    const auto part = [&](int shift) {
        const double value = (color.rgba >> shift & 255) / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * part(24) + 0.7152 * part(16) + 0.0722 * part(8);
}
double contrast(sb::gfx::Color a, sb::gfx::Color b) {
    return (std::max(light(a), light(b)) + 0.05) / (std::min(light(a), light(b)) + 0.05);
}
}  // namespace

TEST(texts_can_be_read_on_every_background) {
    for (const uint32_t tint : {0xFFFFFFu, 0xFF0000u, 0x00FF00u, 0x0000FFu, 0xFFFF00u, 0x00FFFFu, 0xFF00FFu})
        for (int place = 0; place <= 1000; place += 100)
            for (const sb::gfx::Color text : {sbui::theme::TEXT, sbui::theme::QUIET, sbui::theme::INFO, look::accent})
                CHECK(contrast(text, look::ground(tint, place)) >= 4.5);
    CHECK(look::ground(0, 0).rgba == sbui::theme::GROUND.rgba);
    // The colour can be seen at the top, and goes away towards the bottom.
    CHECK((look::ground(0xFF0000, 0).rgba >> 24) > 50 && (look::ground(0xFF0000, 1000).rgba >> 24) < 30);
}

TEST_MAIN
