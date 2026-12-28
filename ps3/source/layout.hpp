// Where things go on the screen, which is always 1280 x 720 here. Without drawing, so that the PC tests cover it.
#pragma once
#include "rb/app.hpp"
#include "sbui/nav.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace layout {

using sbui::Rect;
// The width of a line of text at a font size.
using Measure = std::function<int(int size, std::string_view text)>;

// TVs can hide a strip along each edge.
inline constexpr int left = 60, right = 1220, width = right - left;
inline constexpr int titleY = 34, contentTop = 92, contentBottom = 624, barY = 640;

inline constexpr int titleSize = 32, textSize = 22, smallSize = 20;
inline constexpr int textLine = 28, smallLine = 27;

// The text, or its start with an ellipsis.
std::string fit(const Measure&, int size, int width, std::string_view text);
// At most `most` lines, broken between words where that is possible. The last one is cut as fit does.
std::vector<std::string> wrap(const Measure&, int size, int width, size_t most, std::string_view text);

struct RowText {
    std::vector<std::string> text, detail, note;
    bool beside = true;  // detail is at the right end of the first line, not below it
    int height = 0;
};
inline constexpr int rowPadding = 8, tickWidth = 40;
RowText lay_out(const Measure&, const rb::Row&, int width);

// The first row to draw, so that the cursor's row can be seen and the list moves as little as possible. `before`: the last result.
// answers: so many of the last rows are shown together when the cursor is on one of them.
int first_row(const std::vector<rb::Row>& rows, const std::vector<int>& heights, int cursor, int before, int area, int answers = 0);
// firstRow, which counts from the first row of the View, when that is another one of the whole list than before.
int row_after_sliding(int firstRow, int before, int now);
// How many rows fit from `first` on.
int rows_that_fit(const std::vector<int>& heights, int first, int area);

// The menu at the left, and the page beside it. whoY: the line below the menu.
inline constexpr int sideWidth = 272, mainLeft = 304, mainWidth = 916, whoY = 598;
inline constexpr Rect logo = {48, 31, 40, 40};
inline constexpr int menuRadius = 8;
// The box of a place in the menu. It begins outside the screen, so that it reaches the edge without a round corner. The text
// in it has a place of its own, where every TV shows it, and doesn't move with the box.
Rect menu_item(int index);

// Home.
// A button above the consoles, and a console.
inline constexpr int shelfHeight = 44;
Rect shelf_button(int index);
Rect tile(int index);
// A console's name, always in letters of the same weight. y: of its first line, from the top of the tile. The number of
// games has the line below the name.
struct TileName {
    std::vector<std::string> lines;
    int size, step, y;
};
TileName tile_name(const Measure&, std::string_view name, bool withIcon);
// Smaller above a name of two lines.
Rect tile_icon(const Rect& tile, size_t nameLines);

// The library. nameY: the line below the covers.
inline constexpr int nameY = 596;
inline constexpr int coverColumns = 5, coverBoxWidth = 154, coverBoxHeight = 208;
Rect cover_cell(int index);
inline constexpr Rect gridArea = {300, 88, 850, 496};  // nothing of a cover is drawn outside
Rect letter_box(int index);                            // from 0 to 26
char letter_in(int index, bool fromZ);                 // the letter in that box: from '#' to 'Z', or the other way
// The places of `count` cells or tiles, the nearest to the cursor first.
std::vector<int> nearest_cells(int cursor, int count, int columns = coverColumns);

// The library as a list. The frame of the chosen row is 4 pixels wide, around the row.
inline constexpr int listRows = 8, listFrame = 4;
Rect list_row(int index);
// What a row holds. The name begins at name, and the state and the size end at stateEnd and sizeEnd.
struct GameLine {
    Rect cover, tick;
    int name, stateEnd, sizeEnd;
};
GameLine game_line(const Rect& row);
inline constexpr int widestState = 190;
// The same beside every state, so that a download's progress doesn't move the end of a long name.
int game_name_width(bool withState);

// A line over the page that begins at x, above the bottom bar. As a list it leaves the last row and the letters free.
Rect notice_box(int x, bool asList);

// View::keys without the hints that have no room: first the letters go, then the pages, then the order, then the other
// view. Never another one.
using Hints = decltype(rb::View::keys);
Hints hints_that_fit(Hints, const std::function<int(const Hints::value_type&)>& width, int room);

// The game's own page: its cover, and the list beside it.
inline constexpr Rect bigCover = {mainLeft, contentTop, 330, 446};
inline constexpr int gameTextLeft = 670, gameTextWidth = right - gameTextLeft;
// What the page says besides: a button, and a fact with its name before it.
inline constexpr int buttonHeight = 50, buttonFrame = 6, buttonRow = 70, buttonSize = 24, factName = 150, factSize = 21;
struct FactText {
    std::vector<std::string> value, note;
    int height = 0;
};
FactText lay_out_fact(const Measure&, const rb::Row&, int width);

// Downloads. The height is at least 92, and 8 pixels follow it.
struct DownloadRow {
    Rect box, cover, text;
};
DownloadRow download_row(int y, int height);
inline constexpr int downloadGap = 8, downloadWidth = 812;  // the width of its text
inline constexpr int downloadNameSize = 23, fileLine = 26, filesGap = 6;
// One on its way has two bars. Below its name and the line with "Whole game": the first bar, the step's line, its bar, the
// file and what comes then. A bar's area is the bar with the space around it.
inline constexpr int wholeBar = 12, wholeBarArea = 25, stepBar = 6, stepBarArea = 20, thenSize = 18, thenLine = 22;
struct DownloadText {
    std::string name;
    std::vector<std::string> status, note;
    std::string step, file, then;  // of one on its way, which has no status and no note
    int height = 0;  // with the bars and the files; the same for all steps
};
DownloadText lay_out_download(const Measure&, const rb::Row&, int width);

// Making room: rows with a box to tick, a file's name and its size, and below them a bar of the space.
struct RoomRow {
    Rect box, tick;
    int text, sizeEnd;  // where the texts begin, and where the size ends
};
RoomRow room_row(int y, int height);
struct RoomText {
    std::string name;
    std::vector<std::string> note;
    int height = 0;  // of the box
};
// A name that is too long is cut in the middle, because files of one game often differ only at the end.
RoomText lay_out_room(const Measure&, const rb::Row&);
inline constexpr int roomGap = 8;  // below each box
inline constexpr int roomRowsBottom = 556, spaceText = 564;
inline constexpr Rect spaceBar = {mainLeft, 598, mainWidth, 12};

// A card in the middle of the page, over it: its title, then rows that are `height` high together.
inline constexpr int cardWidth = 520, cardPadding = 32, cardTitle = 56, cardTextWidth = cardWidth - 2 * cardPadding;
Rect card_box(int height);

// A picture of this size in the middle of a box.
Rect centred(const Rect& box, int width, int height);

// The position and height of the thumb in a scroll bar. Height 0: all is on the screen.
struct Thumb {
    int y = 0, height = 0;
};
Thumb scroll_thumb(int first, int shown, int total, int area);

}  // namespace layout
