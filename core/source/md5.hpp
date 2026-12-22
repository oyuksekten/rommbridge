// MD5 from RFC 1321, for files that RomM has no SHA-1 of.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace rb {

class Md5 {
public:
    void add(const void* data, size_t size);
    std::array<uint8_t, 16> done() const;

private:
    void block(const uint8_t* data);

    std::array<uint32_t, 4> state_{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    uint64_t length_ = 0;
    std::array<uint8_t, 64> rest_{};  // the last length_ % 64 bytes
};

}  // namespace rb
