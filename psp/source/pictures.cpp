#include "pictures.hpp"

#include "../../core/source/saved_covers.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>

namespace {

// One at a time. For all below, and so that never two pictures take their memory at once.
rb::Lock& decoding() {
    static rb::Lock lock;
    return lock;
}

// All that stb_image holds, so that a small file can't unpack to any size. Each block starts with its size.
constexpr size_t headSize = 16;
size_t held = 0, mostHeld = 0;
bool memoryRanOut = false;  // there was too little, which can be better later
const FreeMemory* freeMemory = nullptr;  // of the picture that is being decoded

void give_back(void* data) {
    char* block = static_cast<char*>(data) - headSize;
    size_t size;
    std::memcpy(&size, block, sizeof size);
    held -= size;
    std::free(block);
}
void* take(size_t size) {
    char* block = static_cast<char*>(std::malloc(size + headSize));
    if (!block) return nullptr;
    std::memcpy(block, &size, sizeof size);
    held += size;
    return block + headSize;
}

void counted_free(void* data) {
    if (data) give_back(data);
}
void* counted_malloc(size_t size) {
    constexpr size_t large = 64 << 10;  // the few blocks that count
    if (size > mostHeld || held > mostHeld - size) return nullptr;
    // The other threads need memory meanwhile.
    const bool fits = size < large || !*freeMemory || (*freeMemory)() >= size + spareMemory;
    void* data = fits ? take(size) : nullptr;
    memoryRanOut |= !data;
    return data;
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
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MALLOC(size) counted_malloc(size)
#define STBI_REALLOC_SIZED(old, oldSize, size) counted_realloc(old, oldSize, size)
#define STBI_FREE(data) counted_free(data)
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#define STBIW_JPG_HALVES_COLOUR(quality) false
#include <stb_image_write.h>

namespace {

struct Size {
    int width = 0, height = 0;
};
// A PNG starts with its mark and the IHDR chunk, which holds the size.
bool is_png(std::string_view file) {
    constexpr std::string_view start("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR", 16);
    return file.size() >= 24 && file.starts_with(start);
}
// No value when the app doesn't open such a file.
std::optional<Size> size_of(std::string_view file) {
    if (file.size() > coverBytes || !is_png(file)) return {};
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

using Decoded8 = std::unique_ptr<unsigned char, void (*)(void*)>;

// Needs decoding() held, also until the result is gone.
template <int channels>
Decoded8 decode(std::string_view file, Size& size, size_t most, bool* ranOut, const FreeMemory& memory) {
    const size_t pixels = static_cast<size_t>(size.width) * static_cast<size_t>(size.height);
    held = 0;
    mostHeld = most;
    memoryRanOut = false;
    freeMemory = &memory;
    int channelsInFile = 0;
    // The unpacked file and the picture are there together. With an alpha channel in the file the first two take a third more
    // than here, also when only the colours are wanted. counted_malloc sees to that.
    unsigned char* data = pixels * channels * 2 > most
                              ? nullptr
                              : stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), static_cast<int>(file.size()),
                                                      &size.width, &size.height, &channelsInFile, channels);
    if (ranOut) *ranOut = !data && memoryRanOut;
    return {data, counted_free};
}

}  // namespace

Picture decode_cover(std::string_view file, size_t most, bool* ranOut, const FreeMemory& memory) {
    auto size = size_of(file);
    if (!size) return {};
    const std::lock_guard<rb::Lock> guard(decoding());
    const auto pixels = decode<3>(file, *size, most, ranOut, memory);
    return pixels ? scaled<3>(pixels.get(), *size, largeCover) : Picture{};
}

std::string pack_cover(std::string_view file, bool& later, const FreeMemory& memory, rb::CoverCounts* counts) {
    using Counts = rb::CoverCounts;
    std::string result;
    later = false;
    try {
        if (const Picture picture = decode_cover(file, decodingBytes, &later, memory)) result = compressed(picture);
    } catch (const std::bad_alloc&) {
        later = true;
    }
    if (counts)
        counts->add(!result.empty() ? Counts::Opened : !is_png(file) ? Counts::NotPng : !size_of(file) ? Counts::TooLarge : Counts::Damaged);
    return result;
}

std::string compressed(const Picture& picture, int quality) {
    std::string file;
    file.reserve(20 << 10);  // more than nearly all of them take
    const auto add = [](void* to, void* data, int size) { static_cast<std::string*>(to)->append(static_cast<const char*>(data), static_cast<size_t>(size)); };
    static_assert(std::endian::native == std::endian::little);  // so a Pixel has red, green and blue in this order
    if (!stbi_write_jpg_to_func(add, &file, picture.width, picture.height, 4, picture.pixels.data(), quality)) file.clear();
    return file;
}

namespace {

constexpr std::string_view packedSign = "C1";
constexpr size_t packedStart = 4;

std::string packed_start(int width, int height) {
    std::string result(packedSign);
    result.reserve(packedStart + static_cast<size_t>(width) * static_cast<size_t>(height) * 2);
    result += static_cast<char>(width);
    result += static_cast<char>(height);
    return result;
}
// The nearest of `most` + 1 steps, for each value of a colour.
template <uint32_t most>
constexpr auto steps = [] {
    std::array<uint8_t, 256> result{};
    for (uint32_t i = 0; i < 256; ++i) result[i] = static_cast<uint8_t>((i * most + 127) / 255);
    return result;
}();
void add_packed(std::string& to, uint32_t red, uint32_t green, uint32_t blue) {
    const uint32_t value = uint32_t{steps<31>[red]} | uint32_t{steps<63>[green]} << 5 | uint32_t{steps<31>[blue]} << 11;
    to += static_cast<char>(value & 255);
    to += static_cast<char>(value >> 8);
}

// Each pixel gets all that it covers, by how much: from one size to one that is only a little smaller, whole pixels would show.
Picture smaller(const Picture& from, Box box) {
    const int width = from.width, height = from.height;
    const bool tall = width * box.h < height * box.w;
    Picture result;
    result.width = tall ? std::max(1, width * box.h / height) : box.w;
    result.height = tall ? box.h : std::max(1, height * box.w / width);
    if (result.width >= width && result.height >= height) return from;
    result.pixels.reserve(static_cast<size_t>(result.width) * static_cast<size_t>(result.height));
    const uint32_t all = static_cast<uint32_t>(width * height);
    for (int y = 0; y < result.height; ++y) {
        const int top = y * height, bottom = top + height;
        for (int x = 0; x < result.width; ++x) {
            const int left = x * width, right = left + width;
            uint32_t red = 0, green = 0, blue = 0;
            for (int sy = top / result.height; sy * result.height < bottom; ++sy) {
                const int part = std::min(bottom, (sy + 1) * result.height) - std::max(top, sy * result.height);
                const Pixel* const line = from.pixels.data() + static_cast<ptrdiff_t>(sy * width);
                for (int sx = left / result.width; sx * result.width < right; ++sx) {
                    const auto weight = static_cast<uint32_t>(part * (std::min(right, (sx + 1) * result.width) - std::max(left, sx * result.width)));
                    const Pixel pixel = line[sx];
                    red += (pixel & 255) * weight;
                    green += (pixel >> 8 & 255) * weight;
                    blue += (pixel >> 16 & 255) * weight;
                }
            }
            result.pixels.push_back(0xFF000000 | (blue / all) << 16 | (green / all) << 8 | red / all);
        }
    }
    return result;
}

}  // namespace

std::string packed(const Picture& picture) {
    std::string result = packed_start(picture.width, picture.height);
    for (const Pixel pixel : picture.pixels) add_packed(result, pixel & 255, pixel >> 8 & 255, pixel >> 16 & 255);
    return result;
}

std::string cover_to_show(std::string_view saved, bool& later, const FreeMemory& memory) try {
    later = false;
    if (saved.size() > rb::SavedCovers::longestPicture || !saved.starts_with("\xFF\xD8\xFF") || !saved.ends_with("\xFF\xD9")) return {};
    const std::lock_guard<rb::Lock> guard(decoding());
    Size size;
    const Decoded8 pixels = decode<3>(saved, size, unpackingBytes, &later, memory);
    if (!pixels || size.width > largeCover.w || size.height > largeCover.h) return {};
    std::string result = packed_start(size.width, size.height);
    const unsigned char* const end = pixels.get() + static_cast<ptrdiff_t>(size.width * size.height) * 3;
    for (const unsigned char* at = pixels.get(); at != end; at += 3) add_packed(result, at[0], at[1], at[2]);
    return result;
} catch (const std::bad_alloc&) {
    later = true;
    return {};
}

namespace {

Picture unpacked(std::string_view file) {
    if (file.size() < packedStart || !file.starts_with(packedSign)) return {};
    Picture large;
    large.width = static_cast<uint8_t>(file[2]);
    large.height = static_cast<uint8_t>(file[3]);
    const size_t count = static_cast<size_t>(large.width) * static_cast<size_t>(large.height);
    if (count == 0 || large.width > largeCover.w || large.height > largeCover.h || file.size() != packedStart + count * 2) return {};
    large.pixels.reserve(count);
    for (size_t at = packedStart; at < file.size(); at += 2) {
        const uint32_t value = static_cast<uint8_t>(file[at]) | static_cast<uint32_t>(static_cast<uint8_t>(file[at + 1])) << 8;
        const uint32_t red = value & 31, green = value >> 5 & 63, blue = value >> 11;
        large.pixels.push_back(0xFF000000 | (blue << 3 | blue >> 2) << 16 | (green << 2 | green >> 4) << 8 | (red << 3 | red >> 2));
    }
    return large;
}

}  // namespace

Pictures unpack_cover(std::string_view file) {
    Pictures result{unpacked(file), {}};
    if (result.large) result.small = smaller(result.large, smallCover);
    return result;
}
Picture cover_for_tile(std::string_view file) {
    const Picture large = unpacked(file);
    return large ? smaller(large, tileCover) : Picture();
}

Picture decode_icon(std::string_view file, Box box, bool* ranOut, const FreeMemory& memory) {
    auto size = size_of(file);
    if (!size) return {};
    const std::lock_guard<rb::Lock> guard(decoding());
    const auto pixels = decode<4>(file, *size, decodingBytes, ranOut, memory);
    return pixels ? scaled<4>(pixels.get(), *size, box) : Picture{};
}

bool Decoder::ready() const { return lock_.ready() && decoding().ready(); }

void Decoder::want(std::vector<std::string> wanted) {
    const std::lock_guard<rb::Lock> guard(lock_);
    std::erase_if(wanted, [&](const std::string& one) {
        return one == current_ || std::ranges::contains(done_, one, &Decoded::name);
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
        now.name = wanted_.front();
        current_ = now.name;
        wanted_.erase(wanted_.begin());
    }
    bool gone = false;
    try {
        const std::string file = file_(now.name);
        gone = file.empty();
        now.picture = decode_icon(file, iconBox, &now.later, memory_);
    } catch (const std::bad_alloc&) {
        now.picture = {};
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

bool covers_round(rb::App& app, Decoder& decoder, bool stopping) {
    const bool decoded = !stopping && decoder.work(), fetched = app.work(rb::Worker::Covers);
    return decoded || fetched;
}
