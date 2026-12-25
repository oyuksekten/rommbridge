#include "pictures.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>

namespace {

// All that stb_image holds, so that a small file can't unpack to any size. Each block starts with its size.
constexpr size_t headSize = 16;
size_t held = 0, mostHeld = 0;
bool memoryRanOut = false;  // malloc had too little, which can be better later

void give_back(void* data) {
    char* block = static_cast<char*>(data) - headSize;
    size_t size;
    std::memcpy(&size, block, sizeof size);
    held -= size;
    std::free(block);
}
void* take(size_t size) {
#ifndef __psp__
    if (held + size > memoryForTest) return nullptr;
#endif
    char* block = static_cast<char*>(std::malloc(size + headSize));
    if (!block) return nullptr;
    std::memcpy(block, &size, sizeof size);
    held += size;
    return block + headSize;
}

// Whether the rest of the app still has enough. In small pieces, because the free memory needn't be in one, and given back at once.
bool enough_is_left() {
    constexpr size_t piece = 32 << 10;
#ifndef __psp__
    largestLookForTest = piece;
#endif
    void* pieces = nullptr;  // each one starts with the place of the one before
    size_t found = 0;
    for (; found < spareMemory; found += piece) {
        void* more = take(piece);
        if (!more) break;
        std::memcpy(more, &pieces, sizeof pieces);
        pieces = more;
    }
    while (pieces) {
        void* before;
        std::memcpy(&before, pieces, sizeof before);
        give_back(pieces);
        pieces = before;
    }
    return found >= spareMemory;
}

void counted_free(void* data) {
    if (data) give_back(data);
}
void* counted_malloc(size_t size) {
    constexpr size_t large = 64 << 10;  // the few blocks that count
    if (size > mostHeld || held > mostHeld - size) return nullptr;
    void* data = take(size);
    if (data && (size < large || enough_is_left())) return data;
    counted_free(data);
    memoryRanOut = true;
    return nullptr;
}
void* counted_realloc(void* old, size_t oldSize, size_t size) {
    void* data = counted_malloc(size);
    if (!data) return nullptr;
    if (old) std::memcpy(data, old, std::min(oldSize, size));
    counted_free(old);
    return data;
}

}  // namespace

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MALLOC(size) counted_malloc(size)
#define STBI_REALLOC_SIZED(old, oldSize, size) counted_realloc(old, oldSize, size)
#define STBI_FREE(data) counted_free(data)
#include <stb_image.h>

namespace {

struct Size {
    int width = 0, height = 0;
};
// A PNG starts with its mark and the IHDR chunk, which holds the size. No value when the app doesn't open such a file.
std::optional<Size> size_of(std::string_view file) {
    constexpr std::string_view start("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR", 16);
    if (file.size() > coverBytes || file.size() < 24 || !file.starts_with(start)) return {};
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
// no edge in its own colour. The sums fit: at most 1000 x 1500 pixels of 255 x 255 are fewer than 2^64, and without alpha 2^32.
template <int channels>
Picture scaled(const unsigned char* source, Size size, Box box) {
    using Sum = std::conditional_t<channels == 4, uint64_t, uint32_t>;
    const auto [width, height] = size;
    const bool tall = width * box.h < height * box.w;
    Picture result;
    result.width = tall ? std::max(1, width * box.h / height) : box.w;
    result.height = tall ? box.h : std::max(1, height * box.w / width);
    result.pixels.reserve(static_cast<size_t>(result.width) * static_cast<size_t>(result.height));
    for (int y = 0; y < result.height; ++y) {
        const int y0 = y * height / result.height, y1 = std::max(y0 + 1, (y + 1) * height / result.height);
        for (int x = 0; x < result.width; ++x) {
            const int x0 = x * width / result.width, x1 = std::max(x0 + 1, (x + 1) * width / result.width);
            Sum red = 0, green = 0, blue = 0, weights = 0;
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
            const auto count = static_cast<Sum>((x1 - x0) * (y1 - y0));
            const Sum alpha = channels == 4 ? weights / count : 255, divisor = std::max<Sum>(weights, 1);
            result.pixels.push_back(static_cast<Pixel>(alpha << 24 | (blue / divisor) << 16 | (green / divisor) << 8 | red / divisor));
        }
    }
    return result;
}

template <int channels>
std::unique_ptr<unsigned char, void (*)(void*)> decode(std::string_view file, Size size, size_t most, bool* ranOut) {
    const size_t pixels = static_cast<size_t>(size.width) * static_cast<size_t>(size.height);
    held = 0;
    mostHeld = most;
    memoryRanOut = false;
    int width = 0, height = 0, channelsInFile = 0;
    // The unpacked file and the picture are there together. With an alpha channel in the file the first two take a third more
    // than here, also when only the colours are wanted. counted_malloc sees to that.
    unsigned char* data = pixels * channels * 2 > most
                              ? nullptr
                              : stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), static_cast<int>(file.size()),
                                                      &width, &height, &channelsInFile, channels);
    if (ranOut) *ranOut = !data && memoryRanOut;
    return {data, counted_free};
}

}  // namespace

Pictures decode_cover(std::string_view file, size_t most, bool* ranOut) {
    const auto size = size_of(file);
    if (!size) return {};
    const auto pixels = decode<3>(file, *size, most, ranOut);
    if (!pixels) return {};
    return {scaled<3>(pixels.get(), *size, largeCover), scaled<3>(pixels.get(), *size, smallCover)};
}

Picture decode_icon(std::string_view file, Box box, bool* ranOut) {
    const auto size = size_of(file);
    if (!size) return {};
    const auto pixels = decode<4>(file, *size, decodingBytes, ranOut);
    return pixels ? scaled<4>(pixels.get(), *size, box) : Picture{};
}

void Decoder::want(std::vector<Wanted> wanted) {
    const std::lock_guard<rb::Lock> guard(lock_);
    std::erase_if(wanted, [&](const Wanted& one) {
        return one == current_ || std::ranges::any_of(done_, [&](const Decoded& done) { return done.wanted == one; });
    });
    wanted_ = std::move(wanted);
}

std::list<Decoded> Decoder::take() {
    const std::lock_guard<rb::Lock> guard(lock_);
    return std::exchange(done_, {});
}

bool Decoder::work() try {
    std::list<Decoded> one(1);  // made now, so that nothing can fail when it is finished
    Decoded& now = one.front();
    {
        const std::lock_guard<rb::Lock> guard(lock_);
        if (wanted_.empty()) return false;
        now.wanted = wanted_.front();
        current_ = now.wanted;
        wanted_.erase(wanted_.begin());
    }
    bool gone = false;
    try {
        const std::string file = file_(now.wanted);
        gone = file.empty();
        if (now.wanted.icon) now.pictures.small = decode_icon(file, iconBox, &now.later);
        else now.pictures = decode_cover(file, decodingBytes, &now.later);
    } catch (const std::bad_alloc&) {
        now.pictures = {};
        now.later = true;
    }
    const std::lock_guard<rb::Lock> guard(lock_);
    current_.reset();
    if (!gone) done_.splice(done_.end(), one);
    return true;
} catch (const std::bad_alloc&) {
    // Not even the names have room. The main thread asks again.
    const std::lock_guard<rb::Lock> guard(lock_);
    current_.reset();
    return false;
}

bool covers_round(rb::App& app, Decoder& decoder) {
    const bool decoded = decoder.work(), fetched = app.work(rb::Worker::Covers);
    return decoded || fetched;
}
