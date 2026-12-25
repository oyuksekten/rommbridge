// SHA-1 from FIPS 180-4.
#include "rb/sha1.hpp"

#include "blocks.hpp"
#include "text.hpp"

#include <bit>
#include <cstring>
#include <utility>

namespace rb {
namespace {

constexpr std::string_view version = "1:";
constexpr size_t stateSize = 20, lengthSize = 8, checksumLength = 8;
static_assert(Sha1::maxSaved == version.size() + 2 * (stateSize + lengthSize + blockSize - 1) + checksumLength);

uint32_t load32(const uint8_t* from) {
    return uint32_t{from[0]} << 24 | uint32_t{from[1]} << 16 | uint32_t{from[2]} << 8 | from[3];
}
void store32(uint8_t* to, uint32_t value) {
    for (int i = 0; i < 4; ++i) to[i] = static_cast<uint8_t>(value >> (24 - 8 * i));
}
void store64(uint8_t* to, uint64_t value) {
    store32(to, static_cast<uint32_t>(value >> 32));
    store32(to + 4, static_cast<uint32_t>(value));
}

int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::string checksum(std::string_view text) {
    Sha1 hash;
    hash.add(text.data(), text.size());
    return hex(hash.done().data(), checksumLength / 2);
}

}  // namespace

// All 80 steps are written out: only then do the words and the variables stay in registers. In a loop the words are in memory, and
// the PS3 waits long for a value that it has just stored.
void Sha1::block(const uint8_t* data) {
    uint32_t words[16];
    [&]<size_t... i>(std::index_sequence<i...>) { ((words[i] = load32(data + 4 * i)), ...); }(std::make_index_sequence<16>());
    uint32_t v[5] = {state_[0], state_[1], state_[2], state_[3], state_[4]};
    const auto step = [&]<size_t i>(uint32_t constant, auto mix) __attribute__((always_inline)) {
        uint32_t& word = words[i % 16];
        if constexpr (i >= 16) word = std::rotl(words[(i + 13) % 16] ^ words[(i + 8) % 16] ^ words[(i + 2) % 16] ^ word, 1);
        // The variables change roles instead of being copied after each step.
        const uint32_t a = v[(80 - i) % 5], c = v[(82 - i) % 5], d = v[(83 - i) % 5];
        uint32_t &b = v[(81 - i) % 5], &e = v[(84 - i) % 5];
        e += std::rotl(a, 5) + mix(b, c, d) + constant + word;
        b = std::rotl(b, 30);
    };
    const auto twenty_steps = [&]<size_t first>(uint32_t constant, auto mix) __attribute__((always_inline)) {
        [&]<size_t... i>(std::index_sequence<i...>) __attribute__((always_inline)) {
            (step.template operator()<first + i>(constant, mix), ...);
        }(std::make_index_sequence<20>());
    };
    const auto parity = [](uint32_t x, uint32_t y, uint32_t z) { return x ^ y ^ z; };
    twenty_steps.template operator()<0>(0x5a827999, [](uint32_t x, uint32_t y, uint32_t z) { return z ^ (x & (y ^ z)); });
    twenty_steps.template operator()<20>(0x6ed9eba1, parity);
    twenty_steps.template operator()<40>(0x8f1bbcdc, [](uint32_t x, uint32_t y, uint32_t z) { return (x & y) | (z & (x | y)); });
    twenty_steps.template operator()<60>(0xca62c1d6, parity);
    state_[0] += v[0];
    state_[1] += v[1];
    state_[2] += v[2];
    state_[3] += v[3];
    state_[4] += v[4];
}

void Sha1::add(const void* data, size_t size) {
    add_blocks(rest_, length_, data, size, [this](const uint8_t* full) { block(full); });
}

std::array<uint8_t, 20> Sha1::done() const {
    Sha1 end = *this;
    const Padding last = padding(length_, std::endian::big);
    end.add(last.bytes.data(), last.size);
    std::array<uint8_t, 20> hash;
    for (size_t i = 0; i < 5; ++i) store32(hash.data() + 4 * i, end.state_[i]);
    return hash;
}

std::string Sha1::save() const {
    uint8_t bytes[stateSize + lengthSize + blockSize];
    for (size_t i = 0; i < 5; ++i) store32(bytes + 4 * i, state_[i]);
    store64(bytes + stateSize, length_);
    const size_t held = length_ % blockSize;
    std::memcpy(bytes + stateSize + lengthSize, rest_.data(), held);
    const std::string text = std::string(version) + hex(bytes, stateSize + lengthSize + held);
    return text + checksum(text);
}

std::optional<Sha1> Sha1::load(std::string_view text) {
    constexpr size_t shortest = version.size() + 2 * (stateSize + lengthSize) + checksumLength;
    if (text.size() < shortest || text.size() > maxSaved || !text.starts_with(version)) return {};
    const size_t end = text.size() - checksumLength;
    if (text.substr(end) != checksum(text.substr(0, end))) return {};

    const std::string_view digits = text.substr(version.size(), end - version.size());
    if (digits.size() % 2 != 0) return {};
    uint8_t bytes[stateSize + lengthSize + blockSize];
    for (size_t i = 0; i < digits.size() / 2; ++i) {
        const int high = digit(digits[2 * i]), low = digit(digits[2 * i + 1]);
        if (high < 0 || low < 0) return {};
        bytes[i] = static_cast<uint8_t>(high << 4 | low);
    }
    Sha1 hash;
    for (size_t i = 0; i < 5; ++i) hash.state_[i] = load32(bytes + 4 * i);
    hash.length_ = uint64_t{load32(bytes + stateSize)} << 32 | load32(bytes + stateSize + 4);
    const size_t held = hash.length_ % blockSize;
    if (digits.size() / 2 != stateSize + lengthSize + held) return {};
    std::memcpy(hash.rest_.data(), bytes + stateSize + lengthSize, held);
    return hash;
}

}  // namespace rb
