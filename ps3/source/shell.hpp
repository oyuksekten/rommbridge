#pragma once
#include "covers.hpp"
#include "rb/app.hpp"
#include "sb/image.hpp"

// Draws App's View with SaveBridge's drawing code. For the main thread, after ps::gfx has been started.
class Shell {
public:
    Shell(CoverDecoder& decoder, bool circleIsOk) : decoder_(decoder), circleIsOk_(circleIsOk) {}

    // Takes over what is to be drawn and asks for the covers it needs. notice: a line above the bottom bar, or empty.
    // True when the screen has to be drawn again.
    bool update(rb::View view, const std::string& notice, int64_t milliseconds);
    // Draws all of it, without showing it yet.
    void draw();
    // Before the renderer goes.
    void forget_covers() { covers_.clear(); }

private:
    void draw_pairing();
    void draw_library();
    void draw_name();
    void draw_letters();
    void draw_scroll_bar(int x, int y, int height, int first, int shown, int total);
    void draw_list(int x, int y, int width);
    void draw_row(const rb::Row& row, int x, int y, int width, int height, bool focused);
    void draw_bar();
    void draw_cover(const rb::Cell& cell, int x, int y, int width, int height, int nameSize);
    // Returns the y below it.
    int draw_message(int x, int y, int width, int size, int line, size_t most);
    std::string dots() const;

    struct Shown {
        sb::gfx::Image image;  // null: no picture that can be shown
        int width = 0, height = 0;
    };

    CoverDecoder& decoder_;
    const bool circleIsOk_;
    RecentCovers<Shown> covers_;
    rb::View view_;
    std::string notice_;
    int dotCount_ = 1;
    int firstRow_ = 0;
    bool drawn_ = false;
};
