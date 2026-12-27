// From the start-up logo to the app's first page: only the two finished pictures are mixed, because drawing the page takes much
// longer than one picture of the TV. fade_weight and mix_pictures are from SaveBridge (shared/ORIGIN.md).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <utility>

inline constexpr int64_t fadeMicroseconds = 250000;

// How much of the page shows after this time, 0 to 256.
inline uint32_t fade_weight(int64_t time, int64_t length) {
    const double x = std::clamp(static_cast<double>(time) / static_cast<double>(length), 0.0, 1.0);
    return static_cast<uint32_t>(x * x * (3 - 2 * x) * 256);
}
// For each of a pixel's four bytes, two at a time. weight: of `to`, 0 to 256.
inline void mix_pictures(const uint32_t* from, const uint32_t* to, uint32_t weight, uint32_t* out, size_t pixels) {
    constexpr uint32_t low = 0x00FF00FF;
    const uint32_t rest = 256 - weight;
    for (size_t i = 0; i < pixels; ++i) {
        const uint32_t f = from[i], t = to[i];
        // Most of both pictures is the same ground.
        out[i] = f == t ? t : (((f & low) * rest + (t & low) * weight) >> 8 & low) | (((f >> 8 & low) * rest + (t >> 8 & low) * weight) & ~low);
    }
}

class Fade {
public:
    // Null when there is no memory: then there is no fade.
    using Allocate = std::function<uint32_t*(size_t pixels)>;
    explicit Fade(Allocate allocate = [](size_t pixels) { return new (std::nothrow) uint32_t[pixels]; })
        : allocate_(std::move(allocate)) {}

    // The canvas with the logo, before anything of the page is drawn into it. Later calls do nothing until run.
    void keep(const uint32_t* canvas, size_t pixels) {
        if (pixels_ != 0) return;  // also when there was no memory: half a page may be in the canvas by now
        from_.reset(allocate_(pixels));
        pixels_ = pixels;
        if (from_) std::copy_n(canvas, pixels, from_.get());
    }
    bool waits() const { return from_ != nullptr; }
    // canvas: holds the page, and does so again afterwards. microseconds: the clock. show: shows the canvas; false ends the
    // fade. mix: as mix_pictures; before its first call the canvas holds the page. Returns how many pictures it showed.
    template <typename Clock, typename Show, typename Mix = decltype(&mix_pictures)>
    int run(uint32_t* canvas, Clock microseconds, Show show, Mix mix = mix_pictures) {
        const std::unique_ptr<uint32_t[]> from = std::move(from_), page(from ? allocate_(pixels_) : nullptr);
        if (!page) return 0;
        std::copy_n(canvas, pixels_, page.get());
        const int64_t start = microseconds();
        int frames = 0;
        for (uint32_t weight = 0; weight < 256; ++frames) {
            weight = fade_weight(microseconds() - start, fadeMicroseconds);
            mix(from.get(), page.get(), weight, canvas, pixels_);
            if (show()) continue;
            std::copy_n(page.get(), pixels_, canvas);
            break;
        }
        return frames;
    }

private:
    Allocate allocate_;
    std::unique_ptr<uint32_t[]> from_;
    size_t pixels_ = 0;
};
