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

// Averages the pixels that fall together. With an alpha channel each colour counts by its alpha, so what is clear leaves
// no edge in its own colour.
template <int channels>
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
            uint64_t red = 0, green = 0, blue = 0, weights = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const unsigned char* pixel = source + static_cast<ptrdiff_t>(sy * width + x0) * channels;
                for (int sx = x0; sx < x1; ++sx, pixel += channels) {
                    uint32_t weight = 1;
                    if constexpr (channels == 4) weight = pixel[3];
                    red += pixel[0] * weight;
                    green += pixel[1] * weight;
                    blue += pixel[2] * weight;
                    weights += weight;
                }
            }
            const uint64_t count = static_cast<uint64_t>((x1 - x0) * (y1 - y0));
            const uint64_t alpha = channels == 4 ? weights / count : 255;
            const uint64_t divisor = std::max<uint64_t>(weights, 1);
            result.pixels.push_back(
                static_cast<uint32_t>(alpha << 24 | (red / divisor) << 16 | (green / divisor) << 8 | blue / divisor));
        }
    }
    return result;
}

template <int channels>
Picture decode(std::string_view file, int boxWidth, int boxHeight) {
    if (!size_is_fine(file)) return {};
    int width = 0, height = 0, channelsInFile = 0;
    const std::unique_ptr<unsigned char, void (*)(void*)> pixels(
        stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), static_cast<int>(file.size()), &width,
                              &height, &channelsInFile, channels),
        std::free);
    return pixels ? scaled<channels>(pixels.get(), width, height, boxWidth, boxHeight) : Picture{};
}

}  // namespace

Picture decode_cover(std::string_view file, int boxWidth, int boxHeight) { return decode<3>(file, boxWidth, boxHeight); }
Picture decode_icon(std::string_view file, int boxWidth, int boxHeight) { return decode<4>(file, boxWidth, boxHeight); }

Picture smaller(const Picture& picture, int boxWidth, int boxHeight) {
    if (!picture) return {};
    try {
        std::vector<unsigned char> colours;
        colours.reserve(picture.pixels.size() * 3);
        for (const uint32_t pixel : picture.pixels)
            for (const int shift : {16, 8, 0}) colours.push_back(static_cast<unsigned char>(pixel >> shift & 255));
        return scaled<3>(colours.data(), picture.width, picture.height, boxWidth, boxHeight);
    } catch (const std::exception&) {
        return {};
    }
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
        const std::string file = file_(cover);
        gone = file.empty();
        picture = (cover.icon ? decode_icon : decode_cover)(file, cover.width, cover.height);
    } catch (const std::exception&) {
        // Out of memory: the name has to do.
    }
    const std::lock_guard<rb::Lock> guard(lock_);
    current_.reset();
    if (!gone) done_.emplace_back(std::move(cover), std::move(picture));
    return true;
}
