// Numbers and texts one after the other, for the files that the app keeps. All numbers are little-endian.
#pragma once
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace rb {

inline uint32_t sum_of(std::string_view data, uint32_t before = 0) {
    return static_cast<uint32_t>(crc32(before, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
}

// A text is its length and its bytes. The two that write and read a number are never inlined: they are used so often that this alone is
// tens of KB of a PSP's memory.
class Writer {
public:
    std::string data;

    [[gnu::noinline]] void number(uint64_t value, size_t bytes) {
        for (size_t i = 0; i < bytes; ++i) data += static_cast<char>(value >> (8 * i) & 255);
    }
    [[gnu::noinline]] void text(std::string_view value) {
        const size_t size = std::min<size_t>(value.size(), 0xFFFF);  // no longer one is real, and the reader's sum is of this
        number(size, 2);
        data += value.substr(0, size);
    }
};
// After anything that doesn't fit all is 0 or empty, and good() is false.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    [[gnu::noinline]] uint64_t number(size_t bytes) {
        uint64_t value = 0;
        const std::string_view from = take(bytes);
        for (size_t i = from.size(); i-- > 0;) value = value << 8 | static_cast<uint8_t>(from[i]);
        return value;
    }
    int whole() { return static_cast<int>(number(4) & 0x7FFFFFFF); }
    [[gnu::noinline]] std::string_view view() { return take(static_cast<size_t>(number(2))); }  // of the data that it was made with
    [[gnu::noinline]] std::string text() { return std::string(view()); }
    size_t left() const { return data_.size(); }
    bool good() const { return good_; }
    bool done() const { return good_ && data_.empty(); }

private:
    std::string_view take(size_t bytes) {
        good_ = good_ && bytes <= data_.size();
        if (!good_) return {};
        const std::string_view part = data_.substr(0, bytes);
        data_.remove_prefix(bytes);
        return part;
    }
    std::string_view data_;
    bool good_ = true;
};

}  // namespace rb
