#pragma once
#include "../../core/source/lock.hpp"

#include <cstdint>
#include <functional>
#include <list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The largest picture file that is opened, in bytes and in pixels.
inline constexpr size_t coverBytes = 1 << 20;
inline constexpr int coverWidth = 1000, coverHeight = 1500;
inline constexpr int smallCoverSide = 256;  // the longest side of small_cover, as large as ps3gba draws it
// How many of them stay in memory, decoded.
inline constexpr size_t coversKept = 24, iconsKept = 16;

struct Picture {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;  // 0xAARRGGBB, row by row. AA is FF in covers
    explicit operator bool() const { return !pixels.empty(); }
};

// Only PNG. The picture fills the box as far as its shape allows. Empty when the file is anything else, damaged or too large.
Picture decode_cover(std::string_view file, int boxWidth, int boxHeight);
// Like decode_cover, but keeps transparency.
Picture decode_icon(std::string_view file, int boxWidth, int boxHeight);
// The colour that a cover has most of, as 0xRRGGBB and as bright as it can be. Strong colours count more than grey ones. 0, which
// stands for none, for a black one and without a picture.
uint32_t tint_of(const Picture&);
// A cover once more, for a smaller box. Empty when there is no memory for it.
Picture smaller(const Picture&, int boxWidth, int boxHeight);

// The cover as a PNG with at most smallCoverSide on each side, and never larger than it was. Empty like decode_cover.
std::string small_cover(std::string_view file);

struct Cover {
    std::string name;  // App's Cell::cover, or Tile::icon
    int width = 0, height = 0;  // the box it has to fit in
    bool icon = false;          // keeps its transparency
    bool operator==(const Cover&) const = default;
};

// Decodes covers and icons on a thread of its own, because a large one takes a third of a second.
class CoverDecoder {
public:
    // file gives the picture file, on the decoder's thread. When it is empty, the cover can be asked for again.
    explicit CoverDecoder(std::function<std::string(const Cover&)> file) : file_(std::move(file)) {}

    bool ready() const { return lock_.ready() && decoding_.ready(); }
    // What is on the screen and not decoded yet. Replaces what was wanted before.
    void want(std::vector<Cover> covers);
    // What is finished since the last call. A picture can be empty: then the game's name has to do.
    std::vector<std::pair<Cover, Picture>> take();
    // For the decoder's thread: decodes one. False when there is nothing to do.
    bool work();
    // small_cover for another thread, while this one decodes nothing: two large pictures at once need too much memory.
    std::string small_cover(std::string_view file);

private:
    const std::function<std::string(const Cover&)> file_;
    rb::Lock decoding_;  // held while a picture is decoded, and never together with lock_
    rb::Lock lock_;
    std::vector<Cover> wanted_;
    std::optional<Cover> current_;
    std::vector<std::pair<Cover, Picture>> done_;
};

// Keeps the values that were used last.
template <typename Value>
class RecentCovers {
public:
    explicit RecentCovers(size_t kept) : kept_(kept) {}

    Value* find(const Cover& cover) {
        for (auto at = values_.begin(); at != values_.end(); ++at) {
            if (at->first != cover) continue;
            values_.splice(values_.begin(), values_, at);
            return &values_.front().second;
        }
        return nullptr;
    }
    void put(Cover cover, Value value) {
        values_.remove_if([&](const auto& entry) { return entry.first == cover; });
        values_.emplace_front(std::move(cover), std::move(value));
        if (values_.size() > kept_) values_.pop_back();
    }
    size_t size() const { return values_.size(); }
    void clear() { values_.clear(); }

private:
    const size_t kept_;
    std::list<std::pair<Cover, Value>> values_;  // the last used one first
};
