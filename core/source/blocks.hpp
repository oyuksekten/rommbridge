// What SHA-1 and MD5 share: they take data in blocks of 64 bytes and end with the same padding.
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rb {

inline constexpr size_t blockSize = 64;

// Calls block for each block that is now full and keeps the last length % 64 bytes in rest.
template <typename Block>
void add_blocks(std::array<uint8_t, blockSize>& rest, uint64_t& length, const void* data, size_t size, Block block) {
    if (size == 0) return;
    const uint8_t* from = static_cast<const uint8_t*>(data);
    const size_t held = length % blockSize;
    length += size;
    if (held > 0) {
        const size_t part = std::min(size, blockSize - held);
        std::memcpy(rest.data() + held, from, part);
        if (held + part < blockSize) return;
        block(rest.data());
        from += part;
        size -= part;
    }
    for (; size >= blockSize; from += blockSize, size -= blockSize) block(from);
    std::memcpy(rest.data(), from, size);
}

struct Padding {
    std::array<uint8_t, blockSize + 8> bytes{0x80};
    size_t size;
};
// order: of the length in bits at the end.
inline Padding padding(uint64_t length, std::endian order) {
    Padding result;
    const size_t held = length % blockSize;
    const size_t at = (held < 56 ? 56 : 120) - held;
    for (int i = 0; i < 8; ++i)
        result.bytes[at + i] = static_cast<uint8_t>(length * 8 >> (order == std::endian::big ? 56 - 8 * i : 8 * i));
    result.size = at + 8;
    return result;
}

}  // namespace rb
