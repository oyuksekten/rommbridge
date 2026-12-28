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
#include <zlib.h>

namespace {

constexpr std::string_view pngMark("\x89PNG\r\n\x1a\n", 8);

struct Size {
    int width = 0, height = 0;
};
// A PNG starts with its mark and the IHDR chunk, which holds the size. No value when the app doesn't open such a file.
std::optional<Size> size_of(std::string_view file) {
    constexpr std::string_view chunk("\0\0\0\x0dIHDR", 8);
    if (file.size() > coverBytes || file.size() < 24 || !file.starts_with(pngMark) || file.substr(8, 8) != chunk) return {};
    const auto number = [&](size_t at) {
        uint32_t value = 0;
        for (size_t i = 0; i < 4; ++i) value = value << 8 | static_cast<uint8_t>(file[at + i]);
        return value;
    };
    const uint32_t width = number(16), height = number(20);
    if (width < 1 || width > coverWidth || height < 1 || height > coverHeight) return {};
    return Size{static_cast<int>(width), static_cast<int>(height)};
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
    if (!size_of(file)) return {};
    int width = 0, height = 0, channelsInFile = 0;
    const std::unique_ptr<unsigned char, void (*)(void*)> pixels(
        stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), static_cast<int>(file.size()), &width,
                              &height, &channelsInFile, channels),
        std::free);
    return pixels ? scaled<channels>(pixels.get(), width, height, boxWidth, boxHeight) : Picture{};
}

void add_number(std::string& text, uint32_t value) {
    for (const int shift : {24, 16, 8, 0}) text += static_cast<char>(value >> shift & 255);
}
void add_chunk(std::string& png, std::string_view name, std::string_view data) {
    add_number(png, static_cast<uint32_t>(data.size()));
    const size_t start = png.size();
    png += name;
    png += data;
    add_number(png, static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(png.data() + start),
                                                static_cast<uInt>(png.size() - start))));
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

uint32_t tint_of(const Picture& picture) {
    uint64_t sums[3] = {}, all = 0;
    for (size_t i = 0; i < picture.pixels.size(); i += 5) {  // enough of them, and no single column
        const uint32_t pixel = picture.pixels[i], red = pixel >> 16 & 255, green = pixel >> 8 & 255, blue = pixel & 255;
        const uint32_t weight = 8 + std::max({red, green, blue}) - std::min({red, green, blue});
        sums[0] += red * weight;
        sums[1] += green * weight;
        sums[2] += blue * weight;
        all += weight;
    }
    const uint64_t most = std::max({sums[0], sums[1], sums[2]});
    if (all == 0 || most / all < 8) return 0;
    return static_cast<uint32_t>(sums[0] * 255 / most << 16 | sums[1] * 255 / most << 8 | sums[2] * 255 / most);
}

std::string small_cover(std::string_view file) {
    const std::optional<Size> size = size_of(file);
    if (!size) return {};
    const int box = std::min(smallCoverSide, std::max(size->width, size->height));
    const Picture picture = decode_cover(file, box, box);
    if (!picture) return {};
    std::string rows;
    rows.reserve(picture.pixels.size() * 3 + static_cast<size_t>(picture.height));
    for (size_t i = 0; i < picture.pixels.size(); ++i) {
        if (i % static_cast<size_t>(picture.width) == 0) rows += '\0';  // this row has no filter
        for (const int shift : {16, 8, 0}) rows += static_cast<char>(picture.pixels[i] >> shift & 255);
    }
    uLongf length = compressBound(static_cast<uLong>(rows.size()));
    std::string packed(length, '\0');
    if (compress(reinterpret_cast<Bytef*>(packed.data()), &length, reinterpret_cast<const Bytef*>(rows.data()),
                 static_cast<uLong>(rows.size())) != Z_OK)
        return {};
    packed.resize(length);

    std::string header;
    add_number(header, static_cast<uint32_t>(picture.width));
    add_number(header, static_cast<uint32_t>(picture.height));
    header += std::string_view("\x08\x02\0\0\0", 5);  // 8 bits for each of red, green and blue
    std::string png(pngMark);
    add_chunk(png, "IHDR", header);
    add_chunk(png, "IDAT", packed);
    add_chunk(png, "IEND", {});
    return png;
}

std::string CoverDecoder::small_cover(std::string_view file) {
    const std::lock_guard<rb::Lock> decoding(decoding_);
    return ::small_cover(file);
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
        const std::lock_guard<rb::Lock> decoding(decoding_);
        picture = (cover.icon ? decode_icon : decode_cover)(file, cover.width, cover.height);
    } catch (const std::exception&) {
        // Out of memory: the name has to do.
    }
    const std::lock_guard<rb::Lock> guard(lock_);
    current_.reset();
    if (!gone) done_.emplace_back(std::move(cover), std::move(picture));
    return true;
}
