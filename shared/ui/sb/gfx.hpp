// SaveBridge's drawing API: filled rectangles and text on the 1280x720 screen. Images are in sb/image.hpp.
// Main thread only: text, text_width, load_image, image_from_jpeg and tile touch the font and renderer. Other threads may only
// queue work (for example sb::toast::show, which draws and measures later, on the main thread).
// There is no colour markup in text: every character is drawn as it is.
#pragma once

#include "sb/image.hpp"

#include <cstdint>
#include <string_view>

namespace sb::gfx
{
    /// @brief 0xRRGGBBAA. An aggregate, so `Color{(rgb << 8) | alpha}` works.
    struct Color
    {
            uint32_t rgba;
    };

    inline constexpr int SCREEN_W = 1280;
    inline constexpr int SCREEN_H = 720;
    inline constexpr int NO_WRAP  = 0;

    /// @brief A rectangle, alpha-blended.
    void fill(int x, int y, int w, int h, Color c);

    /// @brief Text with its top-left at (x, y), wrapped at `wrap` pixels (NO_WRAP for one line). The alpha of `c` is ignored.
    void text(int x, int y, int size, int wrap, Color c, std::string_view text);

    /// @brief The width of one line of text at `size` px.
    int text_width(int size, std::string_view text);

    /// @brief Opens the window, the renderer, JPEG and PNG support and the system font. False on any failure (logged).
    bool start(const char *windowTitle);
    void stop();
    void begin_frame();
    void end_frame();
} // namespace sb::gfx
