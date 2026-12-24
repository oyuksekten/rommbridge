// Makes PNG files for the tests.
#pragma once
#include <zlib.h>

#include <cstdint>
#include <string>

inline std::string number(uint32_t value) {
    return {static_cast<char>(value >> 24), static_cast<char>(value >> 16), static_cast<char>(value >> 8), static_cast<char>(value)};
}
inline std::string chunk(const std::string& name, const std::string& data) {
    const std::string body = name + data;
    const auto crc = crc32(0, reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()));
    return number(static_cast<uint32_t>(data.size())) + body + number(static_cast<uint32_t>(crc));
}
inline std::string packed(const std::string& data) {
    uLongf size = compressBound(data.size());
    std::string result(size, '\0');
    compress2(reinterpret_cast<Bytef*>(result.data()), &size, reinterpret_cast<const Bytef*>(data.data()), data.size(), 9);
    result.resize(size);
    return result;
}
// Red on the left, blue on the right.
inline std::string rows(uint32_t width, uint32_t height) {
    std::string row(1, '\0');
    for (uint32_t x = 0; x < width; ++x) row += x < width / 2 ? std::string("\xff\0\0", 3) : std::string("\0\0\xff", 3);
    std::string all;
    for (uint32_t y = 0; y < height; ++y) all += row;
    return all;
}
inline constexpr char rgb = 2, rgba = 6;
inline std::string png(uint32_t width, uint32_t height, const std::string& data, char colours = rgb) {
    return "\x89PNG\r\n\x1a\n" + chunk("IHDR", number(width) + number(height) + "\x08" + colours + std::string(3, '\0')) +
           chunk("IDAT", packed(data)) + chunk("IEND", "");
}
inline std::string png(uint32_t width, uint32_t height) { return png(width, height, rows(width, height)); }
