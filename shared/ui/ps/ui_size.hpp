// The UI's size: Normal for the buttons, Big (about 25% bigger) while the screen is touched, as the PC app's touch mode (app/ui pad.js
// layout() turns on body.big after a touch). Only ps::Touch::down makes it Big, so a console with no touch screen (the PS4) never is.
// Pure, so the layout model and the host tests share it with the drawing.
#pragma once

namespace ps
{
    enum class Size
    {
        Normal,
        Big
    };

    /// @brief A length or font size `v` of the Normal layout at size `s`: Big is 25% more, to the nearest whole pixel (15% "could
    /// be bigger", in review).
    constexpr int grown(int v, ps::Size s) { return s == ps::Size::Big ? (v * 125 + 50) / 100 : v; }

    /// The largest font size drawn in the regular face (ps::gfx::SEMIBOLD_FROM is 22; the drawing asserts they agree).
    inline constexpr int REGULAR_TEXT_MAX = 21;

    /// @brief A body-text font size `v` (regular face at Normal) at size `s`: grown, but never into the semibold face, which is for
    /// titles. 18 grows to 21, not 23.
    constexpr int grown_text(int v, ps::Size s)
    {
        const int g = ps::grown(v, s);
        return v <= REGULAR_TEXT_MAX && g > REGULAR_TEXT_MAX ? REGULAR_TEXT_MAX : g;
    }
} // namespace ps
