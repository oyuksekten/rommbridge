// The starter's messages as pictures, made at build time by make-pictures.py.
#pragma once
#include <cstdint>

namespace rb::ps5 {

// Pixels of one colour beside each other. The colours are 0xAABBGGRR.
struct Run {
    uint16_t x, y, length;
    uint32_t color;
};
struct Picture {
    uint32_t ground;  // what no run says
    const Run* runs;
    const Run* end;
    const char* notice;  // the same as a notification, in case the picture can't be shown
};
extern const Picture helperMissing;  // no helper answered
extern const Picture appNotOpened;   // one is there, but the app didn't come

}  // namespace rb::ps5
