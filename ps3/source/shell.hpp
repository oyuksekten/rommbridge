#pragma once
#include "covers.hpp"
#include "layout.hpp"
#include "rb/app.hpp"
#include "sb/gfx.hpp"
#include "sb/image.hpp"
#include "sbui/nav.hpp"

#include <optional>

// Draws App's View with SaveBridge's drawing code. For the main thread, after ps::gfx has been started.
class Shell {
public:
    Shell(CoverDecoder& decoder, bool circleIsOk) : decoder_(decoder), circleIsOk_(circleIsOk) {}

    // The picture beside the app's name, a PNG file. Without it only the name stands there.
    void set_logo(std::string_view file);
    // Takes over what is to be drawn and asks for the pictures it needs. notice: a line above the bottom bar, or empty.
    // True when the screen has to be drawn again.
    bool update(rb::View view, const std::string& notice, int64_t milliseconds);
    // Draws all of it, without showing it yet.
    void draw();
    // Before the renderer goes.
    void forget_pictures() {
        covers_.clear();
        icons_.clear();
        logo_ = nullptr;
    }

private:
    uint32_t wanted_tint();
    void draw_ground();
    void draw_menu();
    void draw_pairing();
    void draw_home();
    void draw_tile(const rb::Tile& tile, const sbui::Rect& box, bool chosen);
    void draw_library();
    void draw_covers();
    void draw_game_list();
    void draw_game_row(const rb::Cell& cell, const sbui::Rect& row, bool chosen);
    void draw_name();
    void draw_letters();
    void draw_scroll_bar(int x, int y, int height, int first, int shown, int total);
    void draw_list(int x, int y, int width);
    void draw_message_in_the_middle(int x, int width);
    void draw_room();
    void draw_notice(int x, const std::string& text);
    void draw_download(const rb::Row& row, const layout::DownloadText& text, const sbui::Rect& box, const sbui::Rect& area, bool focused);
    void draw_progress(const sbui::Rect& track, int percent, sb::gfx::Color color);
    void draw_steps(const rb::Row& row, const layout::DownloadText& text, const sbui::Rect& area, sb::gfx::Color quiet);
    void draw_button(const rb::Row& row, int x, int y, bool focused);
    void draw_fact(const rb::Row& row, const layout::FactText& text, int x, int y);
    void draw_row(const rb::Row& row, const layout::RowText& text, int x, int y, int width, bool focused);
    void draw_card();
    void draw_bar();
    // nameSize: of the name that stands in for the picture; 0 for only its first character. small: the library's small one.
    void draw_cover(const std::string& cover, const std::string& name, const sbui::Rect& box, int nameSize, bool small = false);
    // Returns the y below it.
    int draw_message(int x, int y, int width, int size, int line, size_t most);
    std::string dots() const;
    int page_left() const;
    // The View's cursor; -1 while the menu has it.
    int page_cursor() const { return view_.inMenu ? -1 : view_.cursor; }

    struct Shown {
        sb::gfx::Image image;  // null: no picture that can be shown
        int width = 0, height = 0;
        // Only of a library's cover: the same for a row of the list.
        sb::gfx::Image small;
        int smallWidth = 0, smallHeight = 0;
        uint32_t tint = 0;  // see tint_of; not of an icon
    };

    CoverDecoder& decoder_;
    const bool circleIsOk_;
    RecentCovers<Shown> covers_{coversKept}, icons_{iconsKept};
    sb::gfx::Image logo_;
    rb::View view_;                 // the page
    std::optional<rb::View> card_;  // the Card over it, without View::under
    std::string notice_;
    uint32_t tint_ = 0;  // of the background; 0 without one
    int dotCount_ = 1;
    int firstRow_ = 0;
    bool drawn_ = false;
};
