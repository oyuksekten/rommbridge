// SaveBridge's image handle: a texture shared by whoever holds it, drawn stretched. The rest of sb::gfx comes later.
// Main thread only: load_image, image_from_jpeg and tile touch the renderer and the font.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace sb::gfx
{
    class Texture
    {
        public:
            /// @brief What backs the texture; defined by the drawing layer.
            struct Impl;

            explicit Texture(std::unique_ptr<Impl> impl) noexcept;
            ~Texture();

            Texture(const Texture &)            = delete;
            Texture &operator=(const Texture &) = delete;

            /// @brief Draws the whole texture stretched to the rectangle, with linear filtering.
            void draw(int x, int y, int w, int h) const;

            /// @brief Draws the part (sx, sy, sw, sh) of the texture stretched to (x, y, w, h).
            void draw_part(int sx, int sy, int sw, int sh, int x, int y, int w, int h) const;

        private:
            std::unique_ptr<Impl> m_impl;
    };

    /// @brief A shared handle that may be copied, kept and null-checked.
    using Image = std::shared_ptr<Texture>;

    /// @brief A PNG or JPEG file. Null when the file is missing or won't decode.
    sb::gfx::Image load_image(const std::string &path);

    /// @brief A JPEG in memory (a title icon). Null on failure.
    sb::gfx::Image image_from_jpeg(const void *data, size_t size);

    /// @brief The generic 256x256 tile: 0x505050 with the label in white at `size` px, centred across, its top at `top`.
    sb::gfx::Image tile(std::string_view label, int size, int top);
} // namespace sb::gfx
