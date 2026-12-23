#include "sbui/nav.hpp"

#include <algorithm>

namespace sbui
{
    int grid_move(int index, int count, int columns, Move move)
    {
        if (count <= 0 || columns <= 0) { return index; }
        switch (move)
        {
            case Move::Up: return index - columns >= 0 ? index - columns : index;
            // A short last row: Down from a column it doesn't reach lands on its last item.
            case Move::Down:
                if (index + columns < count) { return index + columns; }
                return index / columns < (count - 1) / columns ? count - 1 : index;
            case Move::Left: return index % columns == 0 ? -1 : index - 1;
            case Move::Right: return (index % columns != columns - 1 && index + 1 < count) ? index + 1 : index;
        }
        return index;
    }

    int list_move(int index, int count, Move move)
    {
        if (count <= 0) { return index; }
        if (move == Move::Up) { return std::max(index - 1, 0); }
        if (move == Move::Down) { return std::min(index + 1, count - 1); }
        return index;
    }

    int tab_move(int index, int count, bool right)
    {
        if (count <= 0) { return index; }
        return ((index + (right ? 1 : -1)) % count + count) % count;
    }

    int hit(const std::vector<Rect> &items, int x, int y, int scroll)
    {
        for (size_t i = 0; i < items.size(); i++)
        {
            const Rect &r = items[i];
            const int top = r.y - scroll;
            if (x >= r.x && x < r.x + r.w && y >= top && y < top + r.h) { return static_cast<int>(i); }
        }
        return -1;
    }

    bool drag_moved(const Drag &drag, int y)
    {
        const int delta = y - drag.startY;
        return (delta < 0 ? -delta : delta) >= DRAG_THRESHOLD;
    }

    int drag_scroll(const Drag &drag, int y, int maxScroll)
    {
        return std::clamp(drag.startScroll + (drag.startY - y), 0, std::max(maxScroll, 0));
    }

    bool repeat_fires(long heldBefore, long heldNow)
    {
        if (heldBefore < 0) { return true; }
        const auto steps = [](long held) { return held < REPEAT_DELAY_MS ? 0 : 1 + (held - REPEAT_DELAY_MS) / REPEAT_EVERY_MS; };
        return steps(heldNow) > steps(heldBefore);
    }

    int keep_visible(int itemTop, int itemHeight, int scroll, int viewHeight)
    {
        int result = scroll;
        if (itemTop + itemHeight > scroll + viewHeight) { result = itemTop + itemHeight - viewHeight; }
        if (itemTop < scroll) { result = itemTop; }
        return std::max(result, 0);
    }
} // namespace sbui
