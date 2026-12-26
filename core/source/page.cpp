#include "page.hpp"

#include <algorithm>

namespace rb {

void set_rows(Page& page, std::vector<Row> rows) {
    page.rows = std::move(rows);
    page.cursor = page.rows.empty() ? 0 : std::min(page.cursor, page.rows.size() - 1);
    // Off a row that can't have the cursor: to the next one that can, or else back. When there is none it stays.
    const auto from = page.rows.begin() + static_cast<std::ptrdiff_t>(page.cursor);
    const auto next = std::find_if(from, page.rows.end(), takes_cursor);
    const auto before = next == page.rows.end() ? std::ranges::find_if(page.rows, takes_cursor) : next;
    if (before != page.rows.end()) page.cursor = static_cast<size_t>(before - page.rows.begin());
    scroll(page);
}

void scroll(Page& page) {
    size_t top = page.cursor;
    while (top > 0 && !takes_cursor(page.rows[top - 1])) --top;
    page.first = std::min(page.first, top);
    const size_t last = page.cursor + page.answers >= page.rows.size() ? std::max(page.rows.size(), size_t{1}) - 1 : page.cursor;
    if (last >= page.first + page.shown) page.first = last + 1 - page.shown;
    page.first = std::min(page.first, page.rows.size() - std::min(page.rows.size(), page.shown));
}

void move_in_list(Page& page, int by) {
    const int size = static_cast<int>(page.rows.size()), step = by < 0 ? -1 : 1;
    for (int left = by * step; left > 0; --left) {
        int next = static_cast<int>(page.cursor) + step;
        while (next >= 0 && next < size && !takes_cursor(page.rows[static_cast<size_t>(next)])) next += step;
        if (next < 0 || next >= size) break;
        page.cursor = static_cast<size_t>(next);
    }
    if (size > 0) scroll(page);
}

}  // namespace rb
