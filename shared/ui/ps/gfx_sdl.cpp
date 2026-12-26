// SaveBridge's drawing on the PlayStation consoles, without its logos and what RomMBridge doesn't use: sb::gfx's fill, text and
// textures and ps::gfx's own, on an SDL renderer, with text from stb_truetype and IBM Plex Sans.
// Every texture of ours is made by argb_texture, through ps::texture_pixels. Each is drawn from the source rect of its own image, so
// the columns that adds never show.
#include "ps/gfx.hpp"
#include "sb/gfx.hpp"
#include "ps/texture_pixels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <map>
#include <memory>
#include <memory_resource>
#include <unistd.h>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

// stb_truetype doesn't check all its allocations. These throw, and the memory of a glyph goes with its resource.
#define STBTT_malloc(size, resource) (static_cast<std::pmr::memory_resource *>(resource)->allocate(size))
#define STBTT_free(memory, resource) ((void)(memory), (void)(resource))
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

static_assert(ps::PIXELS_ARGB8888 == SDL_PIXELFORMAT_ARGB8888 && ps::PIXELS_ABGR8888 == SDL_PIXELFORMAT_ABGR8888);

namespace
{
    SDL_Renderer *s_renderer{};
    float s_scale{1.0f};
    /// ps::texture_format of the renderer's own formats (ps::gfx::initialize).
    uint32_t s_textureFormat{ps::PIXELS_ARGB8888};
    /// ps::gfx::set_min_text_px: the smallest text in screen pixels, 0 for none.
    int s_minTextPx{};

    int px(int logical) { return static_cast<int>(std::lround(logical * s_scale)); }

    /// The layout's rect (x, y, w, h) on the screen: both edges scaled, so neighbouring rects never leave a gap.
    SDL_Rect screen_rect(int x, int y, int w, int h) { return {px(x), px(y), px(x + w) - px(x), px(y + h) - px(y)}; }

    uint8_t red(sb::gfx::Color c) { return static_cast<uint8_t>(c.rgba >> 24); }
    uint8_t green(sb::gfx::Color c) { return static_cast<uint8_t>(c.rgba >> 16); }
    uint8_t blue(sb::gfx::Color c) { return static_cast<uint8_t>(c.rgba >> 8); }
    uint8_t alpha(sb::gfx::Color c) { return static_cast<uint8_t>(c.rgba); }

    struct TextureEnd
    {
            void operator()(SDL_Texture *texture) const { SDL_DestroyTexture(texture); }
    };
    using OwnTexture = std::unique_ptr<SDL_Texture, TextureEnd>;

    /// A static texture of our image (argb: width x height, 0xAARRGGBB) on `renderer`, blended, with this scale mode; null if SDL can't
    /// make one. It may be wider than the image: draw it from the source rect {0, 0, width, height}.
    OwnTexture argb_texture(SDL_Renderer *renderer, const uint32_t *argb, int width, int height, SDL_ScaleMode mode)
    {
        const ps::TexturePixels made = ps::texture_pixels(argb, width, height, s_textureFormat);
        if (!renderer || made.pixels.empty()) { return nullptr; }
        OwnTexture texture{SDL_CreateTexture(renderer, s_textureFormat, SDL_TEXTUREACCESS_STATIC, made.width, made.height)};
        if (!texture || SDL_UpdateTexture(texture.get(), nullptr, made.pixels.data(), made.width * 4) != 0) { return nullptr; }
        SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture.get(), mode);
        return texture;
    }

    //                      ---- Fonts ----

    struct Face
    {
            std::vector<unsigned char> data{};
            stbtt_fontinfo info{};
            bool ready{};
    };

    Face s_faces[2]{};

    struct Glyph
    {
            SDL_Texture *texture{};
            int width{}, height{}, left{}, top{};
            /// @brief In screen pixels.
            float advance{};
    };

    std::unordered_map<uint64_t, Glyph> s_glyphs{};

    /// A quarter disc per physical radius: white, with the exact coverage (8x8 supersampled) as alpha. The disc's centre is the
    /// texture's bottom-right corner, so it is the top-left corner of a rounded rect; flips make the other three.
    std::unordered_map<int, SDL_Texture *> s_corners{};

    SDL_Texture *corner_texture(int radius)
    {
        if (auto found = s_corners.find(radius); found != s_corners.end()) { return found->second; }
        std::vector<uint32_t> pixels(static_cast<size_t>(radius) * radius);
        constexpr int N = 8;
        const double r2 = static_cast<double>(radius) * radius;
        for (int y = 0; y < radius; ++y)
        {
            for (int x = 0; x < radius; ++x)
            {
                int hit = 0;
                for (int sy = 0; sy < N; ++sy)
                {
                    for (int sx = 0; sx < N; ++sx)
                    {
                        const double dx = radius - (x + (sx + 0.5) / N);
                        const double dy = radius - (y + (sy + 0.5) / N);
                        if (dx * dx + dy * dy <= r2) { ++hit; }
                    }
                }
                const uint32_t a = static_cast<uint32_t>((hit * 255 + (N * N) / 2) / (N * N));
                pixels[static_cast<size_t>(y) * radius + x] = (a << 24) | 0x00FFFFFFu;
            }
        }
        OwnTexture texture = argb_texture(s_renderer, pixels.data(), radius, radius, SDL_ScaleModeNearest);
        if (!texture) { return nullptr; }
        s_corners.emplace(radius, texture.get());
        return texture.release();
    }

    /// Reads a whole file by lseek and read: the SDK's stat sizes can't be trusted on the PS4 (Global Constraints).
    bool read_file(const char *path, std::vector<unsigned char> &out)
    {
        const int fd = ::open(path, O_RDONLY);
        if (fd < 0) { return false; }
        const off_t size = ::lseek(fd, 0, SEEK_END);
        bool ok          = size > 0 && ::lseek(fd, 0, SEEK_SET) == 0;
        if (ok)
        {
            out.resize(static_cast<size_t>(size));
            size_t done = 0;
            while (ok && done < out.size())
            {
                const ssize_t got = ::read(fd, out.data() + done, out.size() - done);
                if (got <= 0) { ok = false; }
                else { done += static_cast<size_t>(got); }
            }
        }
        ::close(fd);
        return ok;
    }

    /// Of face.data.
    bool use_face(Face &face)
    {
        // A negative offset means the data isn't a font stb_truetype knows.
        const int offset = face.data.empty() ? -1 : stbtt_GetFontOffsetForIndex(face.data.data(), 0);
        face.ready       = offset >= 0 && stbtt_InitFont(&face.info, face.data.data(), offset) != 0;
        return face.ready;
    }

    bool load_face(Face &face, const char *path)
    {
        face.ready = false;
        if (read_file(path, face.data)) { use_face(face); }
        if (!face.ready) { std::printf("can't load the font %s\n", path); }
        return face.ready;
    }

    /// The size glyphs are rasterised at: the font size on the screen, never under ps::gfx::set_min_text_px's.
    int pixel_size(int fontSize) { return std::max({1, s_minTextPx, static_cast<int>(std::lround(fontSize * s_scale))}); }

    /// sbui::plain() writes these as their full-width forms. Nothing switches colour here, and Plex has no full-width forms, so
    /// they are drawn as themselves.
    uint32_t drawn_as(uint32_t codepoint)
    {
        switch (codepoint)
        {
            case 0xFF03: return '#';
            case 0xFF0A: return '*';
            case 0xFF1C: return '<';
            case 0xFF1E: return '>';
            case 0xFF40: return '`';
            case 0xFF3E: return '^';
            case 0xFF04: return '$';
            default: return codepoint;
        }
    }

    /// One UTF-8 character from text at i; i moves past it. A broken sequence reads as U+FFFD and moves one byte.
    uint32_t next_codepoint(std::string_view text, size_t &i)
    {
        const uint8_t lead = static_cast<uint8_t>(text[i]);
        int extra          = 0;
        uint32_t cp        = 0;
        if (lead < 0x80)
        {
            ++i;
            return lead;
        }
        if ((lead & 0xE0) == 0xC0) { extra = 1, cp = lead & 0x1F; }
        else if ((lead & 0xF0) == 0xE0) { extra = 2, cp = lead & 0x0F; }
        else if ((lead & 0xF8) == 0xF0) { extra = 3, cp = lead & 0x07; }
        if (extra == 0 || i + extra >= text.size())
        {
            ++i;
            return 0xFFFD;
        }
        for (int k = 1; k <= extra; ++k)
        {
            const uint8_t next = static_cast<uint8_t>(text[i + k]);
            if ((next & 0xC0) != 0x80)
            {
                ++i;
                return 0xFFFD;
            }
            cp = (cp << 6) | (next & 0x3F);
        }
        i += 1 + extra;
        return drawn_as(cp);
    }

    /// A glyph of the regular or semibold face rasterised at `size` screen pixels. When SDL can't make its texture, it has only its
    /// width, and the next call tries again.
    Glyph glyph_at(bool semibold, int size, uint32_t codepoint)
    {
        Face &face = s_faces[semibold ? 1 : 0];
        if (!face.ready) { return {}; }
        const uint64_t key = (static_cast<uint64_t>(semibold) << 56) | (static_cast<uint64_t>(size) << 32) | codepoint;
        if (auto found = s_glyphs.find(key); found != s_glyphs.end()) { return found->second; }

        const float scale = stbtt_ScaleForMappingEmToPixels(&face.info, static_cast<float>(size));
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&face.info, static_cast<int>(codepoint), &advance, &bearing);
        Glyph g{.advance = advance * scale};

        int w = 0, h = 0, xoff = 0, yoff = 0;
        std::pmr::monotonic_buffer_resource memory{4096};
        face.info.userdata    = &memory;
        unsigned char *bitmap = stbtt_GetCodepointBitmap(&face.info, scale, scale, static_cast<int>(codepoint), &w, &h, &xoff, &yoff);
        OwnTexture texture{};
        if (bitmap && w > 0 && h > 0 && s_renderer)
        {
            // White, with the coverage as alpha; the colour comes from the texture's colour and alpha mods. Drawn 1:1 on whole pixels,
            // so filtering could only blur.
            std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
            for (size_t p = 0; p < pixels.size(); ++p) { pixels[p] = (static_cast<uint32_t>(ps::glyph_alpha(bitmap[p])) << 24) | 0x00FFFFFFu; }
            texture = argb_texture(s_renderer, pixels.data(), w, h, SDL_ScaleModeNearest);
            if (!texture) { return g; }
            g.texture = texture.get();
            g.width   = w;
            g.height  = h;
            g.left    = xoff;
            g.top     = yoff;
        }
        s_glyphs.emplace(key, g);
        (void)texture.release();
        return g;
    }

    Glyph glyph(int fontSize, uint32_t codepoint) { return glyph_at(fontSize >= ps::gfx::SEMIBOLD_FROM, pixel_size(fontSize), codepoint); }

    /// Width of a run in screen pixels.
    float run_width(int fontSize, std::string_view text)
    {
        float width = 0;
        for (size_t i = 0; i < text.size();)
        {
            const uint32_t cp = next_codepoint(text, i);
            if (cp == '\n') { continue; }
            width += glyph(fontSize, cp).advance;
        }
        return width;
    }

    /// The next word: up to and including a space, '/', '_' or '-', as the Switch app breaks lines.
    size_t next_break(std::string_view text, size_t from)
    {
        for (size_t i = from; i < text.size(); ++i)
        {
            const char c = text[i];
            if (c == ' ' || c == '/' || c == '_' || c == '-' || c == '\n') { return i + 1; }
        }
        return text.size();
    }
} // namespace

void ps::gfx::initialize(SDL_Renderer *renderer, float scale)
{
    s_renderer = renderer;
    s_scale    = scale > 0 ? scale : 1.0f;
    if (s_renderer) { SDL_SetRenderDrawBlendMode(s_renderer, SDL_BLENDMODE_BLEND); }
    // The format our textures are made in: one the renderer has itself with 8-bit alpha (the PSP's has ABGR8888, not ARGB8888).
    SDL_RendererInfo info{};
    std::vector<uint32_t> formats{};
    if (s_renderer && SDL_GetRendererInfo(s_renderer, &info) == 0) { formats.assign(info.texture_formats, info.texture_formats + info.num_texture_formats); }
    s_textureFormat = ps::texture_format(formats);
}

SDL_Renderer *ps::gfx::renderer() noexcept { return s_renderer; }

namespace
{
    void (*s_present)(SDL_Renderer *) {};
}

void ps::gfx::present(SDL_Renderer *renderer) noexcept
{
    if (s_present) { s_present(renderer); }
    else { SDL_RenderPresent(renderer); }
}

void ps::gfx::set_present(void (*show)(SDL_Renderer *renderer)) noexcept { s_present = show; }

float ps::gfx::scale() noexcept { return s_scale; }

void ps::gfx::set_min_text_px(int px) noexcept { s_minTextPx = std::max(px, 0); }

namespace
{
    std::string s_menuLabel{"MENU"};
}

void ps::gfx::set_menu_label(std::string_view label) { s_menuLabel = std::string(label); }

std::string_view ps::gfx::menu_label() noexcept { return s_menuLabel; }

void sb::gfx::fill(int x, int y, int width, int height, sb::gfx::Color color)
{
    if (!s_renderer || width <= 0 || height <= 0) { return; }
    const SDL_Rect r = screen_rect(x, y, width, height);
    SDL_SetRenderDrawColor(s_renderer, red(color), green(color), blue(color), alpha(color));
    SDL_RenderFillRect(s_renderer, &r);
}

bool ps::gfx::fill_round(int x, int y, int width, int height, int radius, sb::gfx::Color color)
{
    if (!s_renderer || width <= 0 || height <= 0) { return false; }
    const SDL_Rect r = screen_rect(x, y, width, height);
    const int R      = std::min({px(radius), r.w / 2, r.h / 2});
    SDL_Texture *corner = R > 0 ? corner_texture(R) : nullptr;
    SDL_SetRenderDrawColor(s_renderer, red(color), green(color), blue(color), alpha(color));
    if (!corner)
    {
        return SDL_RenderFillRect(s_renderer, &r) == 0;
    }
    // Three bands that tile the rect exactly, then the corners over the top and bottom bands' ends.
    const SDL_Rect bands[3]{{r.x + R, r.y, r.w - 2 * R, R}, {r.x, r.y + R, r.w, r.h - 2 * R}, {r.x + R, r.y + r.h - R, r.w - 2 * R, R}};
    for (const SDL_Rect &band : bands)
    {
        if (band.w > 0 && band.h > 0) { SDL_RenderFillRect(s_renderer, &band); }
    }
    SDL_SetTextureColorMod(corner, red(color), green(color), blue(color));
    SDL_SetTextureAlphaMod(corner, alpha(color));
    const SDL_Rect src{0, 0, R, R};
    const SDL_Rect tl{r.x, r.y, R, R}, tr{r.x + r.w - R, r.y, R, R}, bl{r.x, r.y + r.h - R, R, R}, br{r.x + r.w - R, r.y + r.h - R, R, R};
    SDL_RenderCopyEx(s_renderer, corner, &src, &tl, 0, nullptr, SDL_FLIP_NONE);
    SDL_RenderCopyEx(s_renderer, corner, &src, &tr, 0, nullptr, SDL_FLIP_HORIZONTAL);
    SDL_RenderCopyEx(s_renderer, corner, &src, &bl, 0, nullptr, SDL_FLIP_VERTICAL);
    SDL_RenderCopyEx(s_renderer, corner, &src, &br, 0, nullptr,
                     static_cast<SDL_RendererFlip>(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL));
    return true;
}

namespace
{
    /// The bar glyphs' textures by shape, pixel width and height, and colours.
    using GlyphKey = std::tuple<int, int, int, uint32_t, uint32_t, int>;
    std::map<GlyphKey, SDL_Texture *> s_barGlyphs{};

    SDL_Texture *bar_glyph_texture(ps::GlyphShape shape, int width, int height, uint32_t body, uint32_t mark, ps::Size size)
    {
        const GlyphKey key{static_cast<int>(shape), width, height, body, mark, static_cast<int>(size)};
        if (auto found = s_barGlyphs.find(key); found != s_barGlyphs.end()) { return found->second; }
        // Big: more pixels to a unit, so the symbol grows with the disc.
        const double scale         = s_scale * ps::grown(100, size) / 100.0;
        const ps::GlyphImage image = ps::draw_bar_glyph(shape, width, height, scale, body, mark);
        // Drawn 1:1.
        if (image.argb.empty()) { return nullptr; }
        OwnTexture texture = argb_texture(s_renderer, image.argb.data(), width, height, SDL_ScaleModeNearest);
        if (!texture) { return nullptr; }
        s_barGlyphs.emplace(key, texture.get());
        return texture.release();
    }
} // namespace

bool ps::gfx::bar_glyph(ps::GlyphShape shape, int x, int y, int width, int height, sb::gfx::Color body, sb::gfx::Color mark, ps::Size size)
{
    if (!s_renderer || width <= 0 || height <= 0) { return false; }
    const SDL_Rect r     = screen_rect(x, y, width, height);
    SDL_Texture *texture = bar_glyph_texture(shape, r.w, r.h, body.rgba >> 8, mark.rgba >> 8, size);
    if (!texture) { return false; }
    SDL_SetTextureAlphaMod(texture, alpha(body));
    const SDL_Rect src{0, 0, r.w, r.h};
    return SDL_RenderCopy(s_renderer, texture, &src, &r) == 0;
}

struct sb::gfx::Texture::Impl
{
        SDL_Texture *texture{};
        int width{};
        int height{};
};

sb::gfx::Texture::Texture(std::unique_ptr<Impl> impl) noexcept : m_impl{std::move(impl)} {}

sb::gfx::Texture::~Texture()
{
    if (m_impl && m_impl->texture) { SDL_DestroyTexture(m_impl->texture); }
}

void sb::gfx::Texture::draw(int x, int y, int w, int h) const
{
    if (!s_renderer || !m_impl || !m_impl->texture) { return; }
    const SDL_Rect r = screen_rect(x, y, w, h);
    SDL_RenderCopy(s_renderer, m_impl->texture, nullptr, &r);
}

void sb::gfx::Texture::draw_part(int sx, int sy, int sw, int sh, int x, int y, int w, int h) const
{
    if (!s_renderer || !m_impl || !m_impl->texture) { return; }
    const SDL_Rect src{sx, sy, sw, sh};
    const SDL_Rect r = screen_rect(x, y, w, h);
    SDL_RenderCopy(s_renderer, m_impl->texture, &src, &r);
}

sb::gfx::Image ps::gfx::texture(SDL_Texture *texture, int w, int h)
{
    OwnTexture owned{texture};
    sb::gfx::Image image = std::make_shared<sb::gfx::Texture>(std::make_unique<sb::gfx::Texture::Impl>(sb::gfx::Texture::Impl{texture, w, h}));
    (void)owned.release();
    return image;
}

bool ps::gfx::fonts_start(const char *regularPath, const char *semiboldPath)
{
    const bool regular  = load_face(s_faces[0], regularPath);
    const bool semibold = load_face(s_faces[1], semiboldPath);
    return regular && semibold;
}

bool ps::gfx::fonts_start(std::span<const unsigned char> regular, std::span<const unsigned char> semibold)
{
    s_faces[0].data.assign(regular.begin(), regular.end());
    s_faces[1].data.assign(semibold.begin(), semibold.end());
    const bool first = use_face(s_faces[0]), second = use_face(s_faces[1]);
    return first && second;
}

void ps::gfx::fonts_stop()
{
    for (auto &[key, g] : s_glyphs)
    {
        if (g.texture) { SDL_DestroyTexture(g.texture); }
    }
    s_glyphs.clear();
    for (auto &[radius, texture] : s_corners)
    {
        if (texture) { SDL_DestroyTexture(texture); }
    }
    s_corners.clear();
    for (auto &[key, texture] : s_barGlyphs)
    {
        if (texture) { SDL_DestroyTexture(texture); }
    }
    s_barGlyphs.clear();
    for (Face &face : s_faces) { face = Face{}; }
}

// The alpha of `color` is applied, although sb/gfx.hpp says text ignores it.
void sb::gfx::text(int x, int y, int fontSize, int wrapWidth, sb::gfx::Color color, std::string_view text)
{
    if (!s_renderer || text.empty()) { return; }
    const int size      = pixel_size(fontSize);
    const float left    = static_cast<float>(px(x));
    const float maxX    = left + wrapWidth * s_scale;
    // Text raised to the minimum size steps its lines by its own size, so wrapped lines don't overlap; otherwise as before.
    const int scaled    = std::max(1, static_cast<int>(std::lround(fontSize * s_scale)));
    const int lineStep  = size > scaled ? std::max(px(fontSize + fontSize / 3), size + size / 3) : px(fontSize + fontSize / 3);
    float penX          = left;
    int baseline        = px(y) + size;

    for (size_t at = 0; at < text.size();)
    {
        const size_t end           = next_break(text, at);
        const std::string_view word = text.substr(at, end - at);
        at                         = end;
        if (wrapWidth > sb::gfx::NO_WRAP && penX > left && penX + run_width(fontSize, word) >= maxX)
        {
            penX = left;
            baseline += lineStep;
        }
        for (size_t i = 0; i < word.size();)
        {
            const uint32_t cp = next_codepoint(word, i);
            if (cp == '\n')
            {
                penX = left;
                baseline += lineStep;
                continue;
            }
            const Glyph g = glyph(fontSize, cp);
            if (g.texture)
            {
                const SDL_Rect src{0, 0, g.width, g.height};
                const SDL_Rect dst{static_cast<int>(std::lround(penX)) + g.left, baseline + g.top, g.width, g.height};
                SDL_SetTextureColorMod(g.texture, red(color), green(color), blue(color));
                SDL_SetTextureAlphaMod(g.texture, alpha(color));
                SDL_RenderCopy(s_renderer, g.texture, &src, &dst);
            }
            penX += g.advance;
        }
    }
}

int sb::gfx::text_width(int fontSize, std::string_view text)
{
    return static_cast<int>(std::lround(run_width(fontSize, text) / s_scale));
}
