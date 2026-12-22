#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

class Sha1 {
public:
    static constexpr size_t maxSaved = 192;

    void add(const void* data, size_t size);
    // The number of bytes added so far.
    uint64_t length() const { return length_; }
    // The hash of everything added so far. More can be added afterwards.
    std::array<uint8_t, 20> done() const;
    // Text of at most maxSaved letters, digits and colons, the same on every machine.
    std::string save() const;
    // Empty when the text isn't exactly what save returned.
    static std::optional<Sha1> load(std::string_view text);

private:
    void block(const uint8_t* data);

    std::array<uint32_t, 5> state_{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    uint64_t length_ = 0;
    std::array<uint8_t, 64> rest_{};  // the last length_ % 64 bytes
};

}  // namespace rb
