#include "layout.hpp"

#include <algorithm>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace layout {
namespace {

bool inside_character(char c) { return (c & 0xC0) == 0x80; }

// The length of the longest start that is at most this wide, in whole characters.
size_t longest(const Measure& measure, int size, int width, std::string_view text) {
    size_t fits = 0, end = text.size();
    while (fits < end) {
        size_t middle = fits + (end - fits + 1) / 2;
        while (middle < text.size() && inside_character(text[middle])) ++middle;
        if (middle <= end && measure(size, text.substr(0, middle)) <= width) {
            fits = middle;
        } else {
            end = fits + (end - fits + 1) / 2 - 1;
            while (end > fits && inside_character(text[end])) --end;
        }
    }
    return fits;
}

std::string_view without_spaces_at_the_end(std::string_view text) {
    while (text.ends_with(' ')) text.remove_suffix(1);
    return text;
}

}  // namespace

std::string fit(const Measure& measure, int size, int width, std::string_view text) {
    if (measure(size, text) <= width) return std::string(text);
    constexpr std::string_view ellipsis = "\u2026";
    const int room = width - measure(size, ellipsis);
    if (room < 0) return {};
    return std::string(without_spaces_at_the_end(text.substr(0, longest(measure, size, room, text)))).append(ellipsis);
}

std::vector<std::string> wrap(const Measure& measure, int size, int width, size_t most, std::string_view text) {
    std::vector<std::string> lines;
    while (!text.empty() && lines.size() < most) {
        const std::string_view line = text.substr(0, text.find('\n'));
        size_t end = longest(measure, size, width, line);
        if (end == line.size()) {
            lines.emplace_back(line);
            text.remove_prefix(std::min(end + 1, text.size()));
            continue;
        }
        if (lines.size() + 1 == most) {
            lines.push_back(fit(measure, size, width, line));
            break;
        }
        if (line[end] != ' ') {
            const size_t gap = end > 0 ? line.find_last_of(" /_-", end - 1) : line.npos;
            if (gap != line.npos) end = gap + 1;
        }
        // Always goes on, even when not one character fits.
        if (end == 0)
            for (end = 1; end < line.size() && inside_character(line[end]);) ++end;
        lines.emplace_back(without_spaces_at_the_end(line.substr(0, end)));
        text.remove_prefix(end);
        while (text.starts_with(' ')) text.remove_prefix(1);
    }
    return lines;
}

RowText lay_out(const Measure& measure, const rb::Row& row, int width) {
    constexpr int gap = 24;
    if (row.tick != rb::Tick::None) width -= tickWidth;
    const int detailWidth = measure(smallSize, row.detail);
    RowText result;
    int textWidth = width;
    if (row.detail.empty()) {
        result.beside = false;
    } else if (measure(textSize, row.text) + gap + detailWidth <= width || detailWidth <= width / 3) {
        result.detail = {row.detail};
        textWidth = width - gap - detailWidth;
    } else {
        result.beside = false;
        result.detail = wrap(measure, smallSize, width, 3, row.detail);
    }
    result.text = wrap(measure, textSize, textWidth, 2, row.text);
    result.note = wrap(measure, smallSize, width, 3, row.note);
    const size_t small = (result.beside ? 0 : result.detail.size()) + result.note.size();
    result.height = 2 * rowPadding + static_cast<int>(std::max<size_t>(result.text.size(), 1)) * textLine +
                    static_cast<int>(small) * smallLine;
    return result;
}

int first_row(const std::vector<rb::Row>& rows, const std::vector<int>& heights, int cursor, int before, int area, int answers) {
    const int count = static_cast<int>(std::min(rows.size(), heights.size()));
    if (count == 0 || cursor < 0 || cursor >= count) return 0;
    const auto height = [&](int from, int to) { return std::accumulate(heights.begin() + from, heights.begin() + to, 0); };
    int top = cursor;
    while (top > 0 && !rb::takes_cursor(rows[static_cast<size_t>(top - 1)])) --top;
    int first = std::clamp(before, 0, top);
    const int last = cursor + answers >= count ? count - 1 : cursor;
    while (first < cursor && height(first, last + 1) > area) ++first;
    while (first > 0 && height(first - 1, count) <= area) --first;
    return first;
}

int row_after_sliding(int firstRow, int before, int now) { return std::max(firstRow + before - now, 0); }

int rows_that_fit(const std::vector<int>& heights, int first, int area) {
    int count = 0;
    for (size_t i = static_cast<size_t>(first); i < heights.size(); ++i) {
        area -= heights[i];
        if (area < 0 && count > 0) break;
        ++count;
    }
    return count;
}

Rect menu_item(int index) { return {-menuRadius, 84 + index * 42, 264 + menuRadius, 42}; }

Rect shelf_button(int index) {
    constexpr int width = 294, gap = 17;
    return {mainLeft + index * (width + gap), contentTop, width, shelfHeight};
}
Rect tile(int index) {
    constexpr int width = 217, height = 148, gap = 14, columnGap = 16, top = contentTop + shelfHeight + 16;
    return {mainLeft + index % rb::tileColumns * (width + columnGap), top + index / rb::tileColumns * (height + gap), width, height};
}
TileName tile_name(const Measure& measure, std::string_view name, bool withIcon) {
    constexpr int width = 201, size = 21, step = 27, countLine = 23;
    if (!withIcon) {
        std::vector<std::string> lines = wrap(measure, size, width, 3, name);
        const int height = static_cast<int>(lines.size()) * step + countLine;
        return {std::move(lines), size, step, (tile(0).h - height) / 2};
    }
    if (measure(size, name) <= width) return {{std::string(name)}, size, step, 89};
    return {wrap(measure, 18, width, 2, name), 18, 21, 72};
}
Rect tile_icon(const Rect& tile, size_t nameLines) {
    const int side = nameLines > 1 ? 58 : 74;
    return {tile.x + (tile.w - side) / 2, tile.y + 10, side, side};
}

Rect cover_cell(int index) {
    constexpr int gap = 18;
    return {mainLeft + index % coverColumns * (coverBoxWidth + gap), contentTop + index / coverColumns * (coverBoxHeight + gap),
            coverBoxWidth, coverBoxHeight};
}

Rect list_row(int index) { return {mainLeft, contentTop + index * 62, 842, 56}; }
GameLine game_line(const Rect& row) {
    return {.cover = {row.x + 7, row.y + 4, 36, 48},
            .tick = {row.x + 800, row.y + 14, 28, 28},
            .name = row.x + 58,
            .stateEnd = row.x + 672,
            .sizeEnd = row.x + 782};
}
int game_name_width(bool withState) {
    const GameLine line = game_line(list_row(0));
    return line.stateEnd - line.name - (withState ? widestState + 24 : 0);
}

Rect notice_box(int x, bool asList) {
    constexpr int height = 48;
    const Rect last = tile(rb::tilesShown - 1);
    return {x, asList ? barY - 4 - height : last.y + last.h - height, asList ? list_row(0).w : right - x, height};
}

Rect letter_box(int index) { return {1194, contentTop + index * 19, 26, 19}; }
char letter_in(int index, bool fromZ) {
    if (fromZ) index = 26 - index;
    return index == 0 ? '#' : static_cast<char>('A' + index - 1);
}

std::vector<int> nearest_cells(int cursor, int count, int columns) {
    std::vector<int> cells(static_cast<size_t>(std::max(count, 0)));
    std::iota(cells.begin(), cells.end(), 0);
    cursor = std::max(cursor, 0);
    std::ranges::stable_sort(cells, {}, [&](int cell) {
        return std::pair(std::abs(cell / columns - cursor / columns), std::abs(cell % columns - cursor % columns));
    });
    return cells;
}

Hints hints_that_fit(Hints hints, const std::function<int(const Hints::value_type&)>& width, int room) {
    for (const rb::Key least : {rb::Key::NextLetter, rb::Key::Next, rb::Key::Sort, rb::Key::ChangeView}) {
        int used = 0;
        for (const auto& hint : hints) used += width(hint);
        if (used <= room) break;
        std::erase_if(hints, [&](const auto& hint) { return hint.first == least; });
    }
    return hints;
}

FactText lay_out_fact(const Measure& measure, const rb::Row& row, int width) {
    constexpr int padding = 4;
    FactText text;
    text.value = wrap(measure, factSize, width - factName, 2, row.detail);
    text.note = wrap(measure, smallSize, width - factName, 3, row.note);
    text.height = 2 * padding + static_cast<int>(std::max<size_t>(text.value.size(), 1)) * textLine +
                  static_cast<int>(text.note.size()) * smallLine;
    return text;
}

DownloadRow download_row(int y, int height) {
    constexpr int padding = 10;
    return {{300, y, 920, height}, {316, y + padding, 54, 72}, {392, y + padding, downloadWidth, height - 2 * padding}};
}

DownloadText lay_out_download(const Measure& measure, const rb::Row& row, int width) {
    constexpr int padding = 10, bar = 15;
    DownloadText text;
    if (!row.step.text.empty()) {
        constexpr int gap = 24;
        // The time beside the name changes all the time, and mustn't move the end of a long name.
        const int time = std::max({measure(smallSize, row.detail), measure(smallSize, "less than a minute left"),
                                   measure(smallSize, "about 23 h 59 min left")});
        text.name = fit(measure, downloadNameSize, width - gap - time, row.text);
        text.step = fit(measure, smallSize, width - gap - measure(smallSize, row.step.detail), row.step.text);
        text.file = fit(measure, smallSize, width, row.step.file);
        text.then = fit(measure, thenSize, width, row.step.then);
        text.height = 2 * padding + textLine + smallLine + wholeBarArea + smallLine + stepBarArea + fileLine + thenLine;
        return text;
    }
    text.name = fit(measure, downloadNameSize, width, row.text);
    if (!row.before.empty()) {
        const std::string end = ": " + row.detail, name = fit(measure, smallSize, width - measure(smallSize, end), row.before);
        text.status = {name.empty() ? fit(measure, smallSize, width, row.detail) : name + end};
    } else if (row.steady) {
        text.status = {fit(measure, smallSize, width, row.detail)};
    } else {
        text.status = wrap(measure, smallSize, width, 3, row.detail);
    }
    text.note = wrap(measure, smallSize, width, 2, row.note);
    text.height = std::max(92, 2 * padding + textLine + static_cast<int>(text.status.size() + text.note.size()) * smallLine +
                                   (row.percent >= 0 ? bar : 0) +
                                   (row.files.empty() ? 0 : filesGap + static_cast<int>(row.files.size()) * fileLine));
    return text;
}

RoomRow room_row(int y, int height) {
    constexpr int size = 30;
    const Rect box = {300, y, 920, height};
    return {box, {box.x + 17, y + (height - size) / 2, size, size}, box.x + 67, box.x + box.w - 16};
}

// Cut in the middle, with a bit more of the end than of the start.
static std::string fit_with_end(const Measure& measure, int size, int width, std::string_view text) {
    if (measure(size, text) <= width) return std::string(text);
    constexpr std::string_view ellipsis = "\u2026";
    const int room = width - measure(size, ellipsis);
    if (room < 0) return {};
    size_t from = 0, to = text.size();  // the end begins at `to` or before it
    while (from < to) {
        const size_t middle = from + (to - from) / 2;
        if (measure(size, text.substr(middle)) <= room * 3 / 5) to = middle;
        else from = middle + 1;
    }
    while (to < text.size() && (inside_character(text[to]) || text[to] == ' ')) ++to;
    const std::string_view end = text.substr(to);
    const std::string_view start = text.substr(0, longest(measure, size, room - measure(size, end), text));
    return std::string(without_spaces_at_the_end(start)).append(ellipsis).append(end);
}

RoomText lay_out_room(const Measure& measure, const rb::Row& row) {
    constexpr int padding = 10, gap = 24;
    const RoomRow place = room_row(0, 0);
    const int width = place.sizeEnd - place.text - gap - measure(smallSize, row.detail);
    RoomText text{fit_with_end(measure, downloadNameSize, width, row.text), wrap(measure, smallSize, width, 2, row.note)};
    text.height = 2 * padding + textLine + static_cast<int>(text.note.size()) * smallLine;
    return text;
}

Rect card_box(int height) {
    return centred({0, 0, left + right, barY}, cardWidth, 2 * cardPadding + cardTitle + height);
}

Rect centred(const Rect& box, int width, int height) {
    return {box.x + (box.w - width) / 2, box.y + (box.h - height) / 2, width, height};
}

Thumb scroll_thumb(int first, int shown, int total, int area) {
    if (shown >= total || total <= 0) return {};
    const int height = std::max(24, area * shown / total);
    return {(area - height) * first / (total - shown), height};
}

}  // namespace layout
