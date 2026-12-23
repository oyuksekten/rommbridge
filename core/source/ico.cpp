#include "ico.hpp"

#include <cstddef>
#include <cstdint>

namespace rb {

// The file is a header of 6 bytes, a directory with 16 bytes for each picture, and the pictures. Numbers are little-endian.
std::string_view png_in_ico(std::string_view file) {
    constexpr std::string_view mark = "\x89PNG\r\n\x1a\n";
    constexpr size_t headerSize = 6, entrySize = 16;
    const auto byte = [&](size_t at) { return static_cast<uint32_t>(static_cast<unsigned char>(file[at])); };
    const auto two = [&](size_t at) { return byte(at) | byte(at + 1) << 8; };
    const auto four = [&](size_t at) { return two(at) | two(at + 2) << 16; };

    if (file.size() < headerSize || two(0) != 0 || two(2) != 1) return {};
    const size_t directoryEnd = headerSize + entrySize * two(4);
    if (file.size() < directoryEnd) return {};

    std::string_view best;
    uint32_t bestArea = 0;
    for (size_t entry = headerSize; entry < directoryEnd; entry += entrySize) {
        const uint32_t width = byte(entry) == 0 ? 256 : byte(entry), height = byte(entry + 1) == 0 ? 256 : byte(entry + 1);
        const uint32_t size = four(entry + 8), start = four(entry + 12);
        if (start < directoryEnd || start > file.size() || size > file.size() - start) continue;
        const std::string_view picture = file.substr(start, size);
        if (!picture.starts_with(mark) || width * height <= bestArea) continue;
        best = picture;
        bestArea = width * height;
    }
    return best;
}

}  // namespace rb
