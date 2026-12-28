// Covers and icons: decoded on another thread, one at a time, and at once made as small as they are drawn. Covers are saved like
// that as JPEG files, and unpacked on another thread too: the app keeps them so that the main thread can show them at once.
#pragma once
#include "../../core/source/lock.hpp"
#include "canvas.hpp"
#include "rb/app.hpp"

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
// The most that decoding may take at once, without the file. 1000 x 1500 takes 8.8 MB, 600 x 900 takes 3.2. With an alpha channel
// it is a third more, so of those files the largest, from about 1000 x 1100, aren't opened.
inline constexpr size_t decodingBytes = 9'500'000;
// How much memory is free. It is asked before each large block of decoding. An empty one means that there is enough.
using FreeMemory = std::function<size_t()>;
// What has to stay free for the rest of the app while a picture is decoded.
inline constexpr size_t spareMemory = 3 << 20;
inline constexpr size_t coversKept = 2, iconsKept = 8;

struct Picture {
    int width = 0, height = 0;
    std::vector<Pixel> pixels;  // row by row. In a cover all are opaque
    explicit operator bool() const { return !pixels.empty(); }
    bool operator==(const Picture&) const = default;
};
// Of a cover both sizes that the pages use.
struct Pictures {
    Picture large, small;  // an icon has only `small`
};

struct Box {
    int w = 0, h = 0;
};
inline constexpr Box largeCover = {124, 186}, smallCover = {124, 150}, iconBox = {32, 32}, tileCover = {92, 44};

// Only PNG. The picture fills the box as far as its shape allows. Empty when the file is anything else, damaged or too large, or
// when there is too little memory. Of two threads one waits for the other.
// ranOut: set when the memory was the reason, so that it can work later.
Picture decode_cover(std::string_view file, size_t most = decodingBytes, bool* ranOut = nullptr, const FreeMemory& memory = {});
// How good the saved JPEG files are, of 100. Their colours aren't halved, because small red writing would blur.
inline constexpr int savedQuality = 80;
// The most that unpacking a saved cover may take at once. It takes about 165 KB.
inline constexpr size_t unpackingBytes = 200'000;
// For rb::Outside::packCover: a JPEG file. counts: optional, for the log.
std::string pack_cover(std::string_view file, bool& later, const FreeMemory& memory = {}, rb::CoverCounts* counts = nullptr);
std::string compressed(const Picture&, int quality = savedQuality);
// For rb::Outside::unpackCover: from the saved file to what `packed` gives. Empty when it isn't a cover that pack_cover has made.
std::string cover_to_show(std::string_view saved, bool& later, const FreeMemory& memory = {});
// A sign, the width and the height, one byte each, and 16 bits for each pixel.
std::string packed(const Picture&);
// Quick. Empty when it isn't a packed cover.
Pictures unpack_cover(std::string_view);
// The same, only for a tile of Home.
Picture cover_for_tile(std::string_view);
// Keeps transparency.
Picture decode_icon(std::string_view file, Box box = iconBox, bool* ranOut = nullptr, const FreeMemory& memory = {});

struct Decoded {
    std::string name;    // Tile::icon
    Picture picture;     // can be empty: then the console has none
    bool later = false;  // there was too little memory, so it is worth another try
};

// For the icons.
class Decoder {
public:
    // file gives the picture's file. When it is empty, the picture can be asked for again. Both are called by the thread that
    // calls work.
    explicit Decoder(std::function<std::string(const std::string&)> file, FreeMemory memory = {})
        : file_(std::move(file)), memory_(std::move(memory)) {}

    bool ready() const;
    // For the main thread. What is on the screen and not decoded yet, the most important first. Replaces what was wanted before.
    void want(std::vector<std::string> wanted);
    // What is finished since the last call.
    std::list<Decoded> take();
    // For one other thread: decodes one. False when there is nothing to do.
    bool work();

private:
    const std::function<std::string(const std::string&)> file_;
    const FreeMemory memory_;
    rb::Lock lock_;
    std::vector<std::string> wanted_;
    std::optional<std::string> current_;
    std::list<Decoded> done_;
};

// One round of the Covers thread. False when there was nothing to do, so that it waits a moment. Both have their turn in each
// round, because App can fetch covers for a long time.
// stopping: the app ends, so nobody looks at a picture any more.
bool covers_round(rb::App& app, Decoder& decoder, bool stopping);

// Keeps those that were used last.
class Recent {
public:
    explicit Recent(size_t kept) : kept_(kept) {}

    const Pictures* find(const std::string& name) {
        for (auto at = pictures_.begin(); at != pictures_.end(); ++at) {
            if (at->first != name) continue;
            pictures_.splice(pictures_.begin(), pictures_, at);
            return &pictures_.front().second;
        }
        return nullptr;
    }
    void put(std::string name, Pictures pictures) {
        pictures_.remove_if([&](const auto& one) { return one.first == name; });
        if (pictures_.size() >= kept_) pictures_.pop_back();
        pictures_.emplace_front(std::move(name), std::move(pictures));
    }
    size_t size() const { return pictures_.size(); }
    size_t bytes() const {
        size_t pixels = 0;
        for (const auto& [name, one] : pictures_) pixels += one.large.pixels.size() + one.small.pixels.size();
        return pixels * sizeof(Pixel);
    }

private:
    const size_t kept_;
    std::list<std::pair<std::string, Pictures>> pictures_;  // the last used one first
};
