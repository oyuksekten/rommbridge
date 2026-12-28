// Draws App's View. For the main thread.
#pragma once
#include "layout.hpp"
#include "pictures.hpp"

class Shell {
public:
    // picture: screenLine * screenHeight pixels that stay the caller's. All is drawn there.
    // decoder: for the icons. cover: gives a packed cover by its name, see pictures.hpp.
    Shell(Pixel* picture, Decoder& decoder, std::function<std::string(const std::string&)> cover)
        : canvas_(picture), decoder_(decoder), cover_(std::move(cover)) {}

    // The two font files. Nothing can be drawn before that. False when they can't be used.
    bool start(std::string regular, std::string bold);
    // The picture beside the app's name, a PNG file. Without it only the name stands there. Before the decoder's thread starts.
    void set_logo(std::string_view file);

    // Draws what has changed since the last call, and asks for the pictures that the page needs. False when the picture is still
    // the same, so that nothing has to be shown. Throws std::bad_alloc without memory: then the next call draws all of it.
    bool draw(const rb::View& view, layout::Around around, int64_t milliseconds);
    // The next call draws all of it, for example after a window of the PSP was drawn over the picture.
    void forget() { whole_ = true; }

    // For what has to know how wide a text is. The same in every call, and on the main thread.
    const Fonts& fonts() const { return fonts_; }
    const Rect& drawn() const { return drawn_; }  // by the last call that returned true
    size_t bytes() const;                         // what the kept letters, pictures and pieces take

private:
    void paint(const layout::Piece& piece, const Rect& area);
    void paint_qr(const layout::Piece& piece, const Rect& area);
    void ask_for_pictures(const rb::View& view, int64_t milliseconds);

    Canvas canvas_;
    Decoder& decoder_;
    const std::function<std::string(const std::string&)> cover_;
    Fonts fonts_;
    Picture logo_;
    Recent covers_{coversKept}, icons_{iconsKept};
    std::pair<std::string, Picture> tile_;  // the cover on Home, by Tile::cover. Empty when it can't be shown
    std::vector<std::pair<std::string, int64_t>> later_;  // had too little memory, and when they are tried again
    std::vector<layout::Piece> pieces_;  // what is in the picture
    bool whole_ = true;
    Rect drawn_;
    std::string qrText_;
    std::vector<uint8_t> qr_;  // as qrcodegen wants it; empty when the text is too long for one
};

inline constexpr int64_t memoryPause = 10'000;  // milliseconds after a picture that had too little memory. Each try takes time

// What has to be drawn again when these pieces take the place of the old ones; empty when nothing.
Rect changed_area(const std::vector<layout::Piece>& before, const std::vector<layout::Piece>& now);
