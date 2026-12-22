#include "md5.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

namespace rb {
namespace {

constexpr size_t blockSize = 64;

// The whole part of 2^32 * |sin(i + 1)|.
constexpr uint32_t sines[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};

uint32_t load32(const uint8_t* from) {
    return uint32_t{from[3]} << 24 | uint32_t{from[2]} << 16 | uint32_t{from[1]} << 8 | from[0];
}
void store32(uint8_t* to, uint32_t value) {
    for (int i = 0; i < 4; ++i) to[i] = static_cast<uint8_t>(value >> (8 * i));
}

}  // namespace

void Md5::block(const uint8_t* data) {
    uint32_t words[16];
    for (int i = 0; i < 16; ++i) words[i] = load32(data + 4 * i);
    auto [a, b, c, d] = state_;
    // Word (first + i * stride) % 16 is used in step i of the round.
    const auto round = [&](int number, int first, int stride, const std::array<int, 4>& turns, auto mix) {
        const auto step = [&](uint32_t& w, uint32_t x, uint32_t y, uint32_t z, int i) {
            w += mix(x, y, z) + words[(first + i * stride) & 15] + sines[number * 16 + i];
            w = x + std::rotl(w, turns[i & 3]);
        };
        for (int i = 0; i < 16; i += 4) {
            step(a, b, c, d, i);
            step(d, a, b, c, i + 1);
            step(c, d, a, b, i + 2);
            step(b, c, d, a, i + 3);
        }
    };
    round(0, 0, 1, {7, 12, 17, 22}, [](uint32_t x, uint32_t y, uint32_t z) { return z ^ (x & (y ^ z)); });
    round(1, 1, 5, {5, 9, 14, 20}, [](uint32_t x, uint32_t y, uint32_t z) { return y ^ (z & (x ^ y)); });
    round(2, 5, 3, {4, 11, 16, 23}, [](uint32_t x, uint32_t y, uint32_t z) { return x ^ y ^ z; });
    round(3, 0, 7, {6, 10, 15, 21}, [](uint32_t x, uint32_t y, uint32_t z) { return y ^ (x | ~z); });
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
}

void Md5::add(const void* data, size_t size) {
    if (size == 0) return;
    const uint8_t* from = static_cast<const uint8_t*>(data);
    const size_t held = length_ % blockSize;
    length_ += size;
    if (held > 0) {
        const size_t part = std::min(size, blockSize - held);
        std::memcpy(rest_.data() + held, from, part);
        if (held + part < blockSize) return;
        block(rest_.data());
        from += part;
        size -= part;
    }
    for (; size >= blockSize; from += blockSize, size -= blockSize) block(from);
    std::memcpy(rest_.data(), from, size);
}

std::array<uint8_t, 16> Md5::done() const {
    Md5 end = *this;
    const size_t held = length_ % blockSize;
    uint8_t padding[blockSize + 8] = {0x80};
    const size_t zerosEnd = held < 56 ? 56 - held : 120 - held;
    store32(padding + zerosEnd, static_cast<uint32_t>(length_ * 8));
    store32(padding + zerosEnd + 4, static_cast<uint32_t>(length_ * 8 >> 32));
    end.add(padding, zerosEnd + 8);
    std::array<uint8_t, 16> hash;
    for (size_t i = 0; i < 4; ++i) store32(hash.data() + 4 * i, end.state_[i]);
    return hash;
}

}  // namespace rb
