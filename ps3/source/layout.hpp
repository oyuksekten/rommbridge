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
inline constexpr int titleY = 36, contentTop = 92, contentBottom = 624, barY = 640;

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
inline constexpr int rowPadding = 8, tickWidth = 40, progressHeight = 16;
RowText lay_out(const Measure&, const rb::Row&, int width);

// The first row to draw, so that the cursor's row can be seen and the list moves as little as possible. `before`: the last result.
int first_row(const std::vector<rb::Row>& rows, const std::vector<int>& heights, int cursor, int before, int area);
// How many rows fit from `first` on.
int rows_that_fit(const std::vector<int>& heights, int first, int area);

// A game in the grid: the box for its cover, and the frame around that when the cursor is on it.
inline constexpr int coverBoxWidth = 128, coverBoxHeight = 150;
Rect grid_cell(int index);
// The cover on the game's own page.
inline constexpr Rect bigCover = {left, contentTop, 320, 450};
// A picture of this size in the middle of a box.
Rect centred(const Rect& box, int width, int height);

// The position and height of the thumb in a scroll bar. Height 0: all is on the screen.
struct Thumb {
    int y = 0, height = 0;
};
Thumb scroll_thumb(int first, int shown, int total, int area);

}  // namespace layout
