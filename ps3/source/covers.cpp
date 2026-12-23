#include "covers.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <mutex>

namespace {

// Enough for 1000 x 1500 with 16 bits for each of four colours. A small file can claim to unpack to any size.
constexpr size_t mostBytes = 16u << 20;
void* limited_malloc(size_t size) { return size > mostBytes ? nullptr : std::malloc(size); }
void* limited_realloc(void* old, size_t size) { return size > mostBytes ? nullptr : std::realloc(old, size); }

}  // namespace

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MALLOC(size) limited_malloc(size)
#define STBI_REALLOC(old, size) limited_realloc(old, size)
#define STBI_FREE(data) std::free(data)
#include <stb_image.h>

namespace {

// A PNG starts with its mark and the IHDR chunk, which holds the size.
bool size_is_fine(std::string_view file) {
    constexpr std::string_view start("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR", 16);
    if (file.size() > coverBytes || file.size() < start.size() + 8 || !file.starts_with(start)) return false;
    const auto number = [&](size_t at) {
        uint32_t value = 0;
        for (size_t i = 0; i < 4; ++i) value = value << 8 | static_cast<uint8_t>(file[at + i]);
        return value;
    };
    const uint32_t width = number(16), height = number(20);
    return width >= 1 && width <= coverWidth && height >= 1 && height <= coverHeight;
}

// Averages the pixels that fall together.
Picture scaled(const unsigned char* source, int width, int height, int boxWidth, int boxHeight) {
    const bool tall = width * boxHeight < height * boxWidth;
    Picture result;
    result.width = tall ? std::max(1, width * boxHeight / height) : boxWidth;
    result.height = tall ? boxHeight : std::max(1, height * boxWidth / width);
    result.pixels.reserve(static_cast<size_t>(result.width) * static_cast<size_t>(result.height));
    for (int y = 0; y < result.height; ++y) {
        const int y0 = y * height / result.height, y1 = std::max(y0 + 1, (y + 1) * height / result.height);
        for (int x = 0; x < result.width; ++x) {
            const int x0 = x * width / result.width, x1 = std::max(x0 + 1, (x + 1) * width / result.width);
            uint32_t red = 0, green = 0, blue = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const unsigned char* pixel = source + static_cast<ptrdiff_t>(sy * width + x0) * 3;
                for (int sx = x0; sx < x1; ++sx, pixel += 3) {
                    red += pixel[0];
                    green += pixel[1];
                    blue += pixel[2];
                }
            }
            const uint32_t count = static_cast<uint32_t>((x1 - x0) * (y1 - y0));
            result.pixels.push_back(0xff000000u | (red / count) << 16 | (green / count) << 8 | blue / count);
        }
    }
    return result;
}

}  // namespace

Picture decode_cover(std::string_view file, int boxWidth, int boxHeight) {
    if (!size_is_fine(file)) return {};
    int width = 0, height = 0, channels = 0;
    const std::unique_ptr<unsigned char, void (*)(void*)> pixels(
        stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), static_cast<int>(file.size()), &width,
                              &height, &channels, 3),
        std::free);
    return pixels ? scaled(pixels.get(), width, height, boxWidth, boxHeight) : Picture{};
}

void CoverDecoder::want(std::vector<Cover> covers) {
    const std::lock_guard<rb::Lock> guard(lock_);
    std::erase_if(covers, [&](const Cover& cover) {
        return cover == current_ || std::ranges::any_of(done_, [&](const auto& done) { return done.first == cover; });
    });
    wanted_ = std::move(covers);
}

std::vector<std::pair<Cover, Picture>> CoverDecoder::take() {
    const std::lock_guard<rb::Lock> guard(lock_);
    return std::exchange(done_, {});
}

bool CoverDecoder::work() {
    Cover cover;
    {
        const std::lock_guard<rb::Lock> guard(lock_);
        if (wanted_.empty()) return false;
        cover = std::move(wanted_.front());
        wanted_.erase(wanted_.begin());
        current_ = cover;
    }
    Picture picture;
    bool gone = false;
    try {
        const std::string file = file_(cover.name);
        gone = file.empty();
        picture = decode_cover(file, cover.width, cover.height);
    } catch (const std::exception&) {
        // Out of memory: the name has to do.
    }
    const std::lock_guard<rb::Lock> guard(lock_);
    current_.reset();
    if (!gone) done_.emplace_back(std::move(cover), std::move(picture));
    return true;
}
