// SHA-1 from FIPS 180-4.
#include "rb/sha1.hpp"

#include "text.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

namespace rb {
namespace {

constexpr size_t blockSize = 64;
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

void Sha1::block(const uint8_t* data) {
    uint32_t words[16];
    for (int i = 0; i < 16; ++i) words[i] = load32(data + 4 * i);
    const auto word = [&](int i) {
        if (i < 16) return words[i];
        uint32_t& w = words[i & 15];
        return w = std::rotl(words[(i + 13) & 15] ^ words[(i + 8) & 15] ^ words[(i + 2) & 15] ^ w, 1);
    };
    auto [a, b, c, d, e] = state_;
    // Five steps at a time, so the variables change roles instead of being copied after each step.
    const auto twenty_steps = [&](int first, uint32_t constant, auto mix) {
        const auto step = [&](uint32_t v, uint32_t& w, uint32_t x, uint32_t y, uint32_t& z, int i) {
            z += std::rotl(v, 5) + mix(w, x, y) + constant + word(i);
            w = std::rotl(w, 30);
        };
        for (int i = first; i < first + 20; i += 5) {
            step(a, b, c, d, e, i);
            step(e, a, b, c, d, i + 1);
            step(d, e, a, b, c, i + 2);
            step(c, d, e, a, b, i + 3);
            step(b, c, d, e, a, i + 4);
        }
    };
    const auto parity = [](uint32_t x, uint32_t y, uint32_t z) { return x ^ y ^ z; };
    twenty_steps(0, 0x5a827999, [](uint32_t x, uint32_t y, uint32_t z) { return z ^ (x & (y ^ z)); });
    twenty_steps(20, 0x6ed9eba1, parity);
    twenty_steps(40, 0x8f1bbcdc, [](uint32_t x, uint32_t y, uint32_t z) { return (x & y) | (z & (x | y)); });
    twenty_steps(60, 0xca62c1d6, parity);
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
}

void Sha1::add(const void* data, size_t size) {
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

std::array<uint8_t, 20> Sha1::done() const {
    Sha1 end = *this;
    const size_t held = length_ % blockSize;
    uint8_t padding[blockSize + 8] = {0x80};
    const size_t zerosEnd = held < 56 ? 56 - held : 120 - held;
    store64(padding + zerosEnd, length_ * 8);
    end.add(padding, zerosEnd + 8);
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
