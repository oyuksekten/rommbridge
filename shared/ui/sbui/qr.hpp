#pragma once
#include <string_view>

namespace sbui
{
    /// @brief Draws a QR code of `text` on the screen: black modules on white with a 4-module quiet zone, the top-left corner of the
    /// white square at (x, y). Its modules are as large as they can be with the square within maxSide pixels.
    /// @return The square's side. 0 if the text does not fit (nothing is drawn).
    int draw_qr(std::string_view text, int x, int y, int maxSide);
} // namespace sbui
