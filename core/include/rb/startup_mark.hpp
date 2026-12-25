// The app's mark (shared/logo.svg) at any moment of its start-up animation, drawn on the CPU. The timing, the colours and the
// light follow SaveBridge's startup_mark (shared/ORIGIN.md); the arrow, the tray and the glow are this app's. Nothing of the
// console here, so the PC tests and tests/startup_preview.sh draw the same pictures.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace startup {

// Seconds
inline constexpr double drawn = 1.2;         // the mark is whole; always played until here
inline constexpr double lightPeriod = 1.2;   // from then on, while the app isn't ready: one pass of the light along the bridge
inline constexpr double lightLength = 0.15;  // of the bridge's length

// The pixels for each unit of the mark's 28 x 28 on a screen of this height: 12 on 720 lines, where the mark has 336. Always
// even. 0 when there is no such screen.
int mark_unit(int screenHeight);

// Whether the light is there. ready: when the app became ready. One that isn't yet at the end of the draw gets a light, which
// then stays until the mark goes.
bool light_at(double seconds, std::optional<double> ready);
// Its middle along the bridge, 0 at the left dot and 1 at the right one. It goes there and back, and turns outside.
double light_middle(double seconds);

// Not for two threads at once.
class Mark {
public:
    // unit: even, 2 to 64, or the mark is empty. Throws when there is no memory.
    explicit Mark(int unit);

    int size() const { return size_; }  // of its side in pixels; 0 when it is empty
    // Draws the whole square over the ground colour, all pixels 0xFFRRGGBB, or on the PSP 0xFFBBGGRR. rowPixels: from one row to
    // the next, at least size().
    void draw(double seconds, bool light, uint32_t* pixels, size_t rowPixels);

private:
    // The mark is the same on both sides of its middle, so only the left half is worked out.
    struct Point {
        uint32_t at;     // in mask_
        float distance;  // to the line, in pixels
        float along;     // 0 where the drawing of the line begins, 1 where it ends
        float x, y;      // of the pixel's middle
    };
    struct Lit {
        uint16_t x, y;
        float strength;  // what the light can do here
        float along;     // the left half of the bridge, 0 to 1
    };
    struct Between {
        uint8_t cell;   // in glow_: this and the next one
        int16_t share;  // of the next one, 0 to 255
    };
    struct Line {
        std::vector<float> x, y, along;  // corners, in pixels
        std::vector<Point> points;       // the pixels that it reaches
    };
    Line line_of(const float (&curve)[4][2], bool fromMiddle) const;
    void draw_line(const Line& line, float done, float halfWidth);
    void draw_dot(float radius);
    void draw_arrow(float done);
    void cover(uint32_t at, float coverage);
    void make_glow();

    int unit_ = 0, size_ = 0, half_ = 0;  // half_: the pixels of a half row
    std::vector<uint8_t> frame_;          // the rounded square's stroke, for each pixel of the half: 0 to 255
    Line bridge_, tray_;
    std::vector<Lit> lit_;
    std::vector<Between> between_;  // for each pixel of a half row
    // Of the picture that is being drawn:
    std::vector<uint8_t> mask_;  // all but the square and the glow, as frame_
    std::vector<float> cells_, across_, blurred_;  // the glow is worked out in cells of half a unit
    std::vector<float> weights_;                   // of the blur, from its middle on
    std::vector<int32_t> glow_;                    // blurred_ in one row, 0 to 65280, with one cell more on each side
};

}  // namespace startup
