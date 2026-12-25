// Draws App's View. For the main thread.
#pragma once
#include "layout.hpp"
#include "pictures.hpp"

class Shell {
public:
    // picture: screenLine * screenHeight pixels that stay the caller's. All is drawn there.
    Shell(Pixel* picture, Decoder& decoder) : canvas_(picture), decoder_(decoder) {}

    // The two font files. Nothing can be drawn before that. False when they can't be used.
    bool start(std::string regular, std::string bold);
    // The picture beside the app's name, a PNG file. Without it only the name stands there. Before the decoder's thread starts.
    void set_logo(std::string_view file);

    // Draws what has changed since the last call, and asks for the pictures that the page needs. False when the picture is still
    // the same, so that nothing has to be shown. Throws std::bad_alloc without memory: then the next call draws all of it.
    bool draw(const rb::View& view, layout::Around around, int64_t milliseconds);
    // The next call draws all of it, for example after a window of the PSP was drawn over the picture.
    void forget() { whole_ = true; }

    const Rect& drawn() const { return drawn_; }  // by the last call that returned true
    size_t bytes() const;                         // what the kept letters, pictures and pieces take

private:
    void paint(const layout::Piece& piece, const Rect& area);
    void paint_qr(const layout::Piece& piece, const Rect& area);
    void ask_for_pictures(const rb::View& view, int64_t milliseconds);

    Canvas canvas_;
    Decoder& decoder_;
    Fonts fonts_;
    Picture logo_;
    Recent covers_{coversKept}, icons_{iconsKept};
    std::vector<std::pair<Wanted, int64_t>> later_;  // had too little memory, and when they are tried again
    std::string cover_;       // the one that the page shows now
    int64_t coverSince_ = 0;  // and since when
    std::vector<layout::Piece> pieces_;  // what is in the picture
    bool whole_ = true;
    Rect drawn_;
    std::string qrText_;
    std::vector<uint8_t> qr_;  // as qrcodegen wants it; empty when the text is too long for one
};

// While the cursor runs through a list, covers that are gone at once aren't decoded.
inline constexpr int64_t coverPause = 200;  // milliseconds
inline constexpr int64_t memoryPause = 10'000;  // after a picture that had too little memory. Each try takes time

// What has to be drawn again when these pieces take the place of the old ones; empty when nothing.
Rect changed_area(const std::vector<layout::Piece>& before, const std::vector<layout::Piece>& now);
