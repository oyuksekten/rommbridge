#pragma once
#include <vector>

/// Where focus goes on a d-pad press, which item a touch lands on and how a drag scrolls. Plain C++ so the host tests cover it;
/// nothing here draws or reads input.
namespace sbui
{
    struct Rect
    {
        int x{}, y{}, w{}, h{};
    };

    enum class Move
    {
        Up,
        Down,
        Left,
        Right
    };

    /// A touch that moves less than this many pixels is a tap, anything further is a drag.
    inline constexpr int DRAG_THRESHOLD = 12;

    /// Focus in a grid of `count` items laid out `columns` wide. Stays inside [0, count); Left from the first column returns -1 (focus
    /// goes to the side column). Down onto a short last row from a column it doesn't reach goes to its last item.
    int grid_move(int index, int count, int columns, Move move);

    /// Focus in a list. Up and Down only; other moves return `index`.
    int list_move(int index, int count, Move move);

    /// L and R across tabs, wrapping at both ends.
    int tab_move(int index, int count, bool right);

    /// Index of the item under a touch at (x, y), or -1. Item rects are in content coordinates; their screen y is `rect.y - scroll`.
    int hit(const std::vector<Rect> &items, int x, int y, int scroll);

    /// A touch in progress: where it went down and the scroll at that moment. `moved` turns true once it becomes a drag.
    struct Drag
    {
        int startY{}, startScroll{};
        bool moved{};
    };

    /// True once a touch now at y has travelled DRAG_THRESHOLD or more from where it went down.
    bool drag_moved(const Drag &drag, int y);

    /// The scroll for a touch now at `y`: startScroll + (startY - y), clamped to [0, maxScroll].
    int drag_scroll(const Drag &drag, int y, int maxScroll);

    /// A held direction moves once when pressed, then after REPEAT_DELAY_MS once every REPEAT_EVERY_MS.
    inline constexpr long REPEAT_DELAY_MS = 400;
    inline constexpr long REPEAT_EVERY_MS = 90;

    /// True when a direction held for `heldBefore` ms last frame and `heldNow` ms now should move once more. A negative heldBefore
    /// means it was pressed this frame.
    bool repeat_fires(long heldBefore, long heldNow);

    /// The scroll that keeps an item on screen: unchanged if it already is, otherwise just enough to show it. Never below 0.
    int keep_visible(int itemTop, int itemHeight, int scroll, int viewHeight);
} // namespace sbui
