// Only for the PC frame-loop test. The package uses the SDK's demo_renderer.hpp.
#pragma once
#include <cstdint>

namespace ps5::demo {
using Color = uint32_t;
struct Canvas {
    void clear(Color color);
    void rectangle(int x, int y, int w, int h, Color color);
};
[[noreturn]] void run_frames(void (*draw)(Canvas&) noexcept, const char*);
}  // namespace ps5::demo
