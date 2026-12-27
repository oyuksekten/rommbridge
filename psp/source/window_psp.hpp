// The picture on the PSP's screen, and the PSP's own windows over it: its keyboard and its choice of a Wi-Fi connection. For the
// main thread.
#pragma once
#include "canvas.hpp"
#include "osk_text.hpp"

#include <cstdint>
#include <memory>

class Display {
public:
    Display();
    ~Display();

    // False without memory. The picture is black.
    bool start();
    void stop();

    // screenLine * screenHeight pixels, where the app draws.
    Pixel* picture() const { return picture_; }
    // The picture as it is now comes with the screen's next frame. Not more than once for each frame.
    void show();

    // The windows, one at a time. 0, or the number of the PSP's error.
    int open_keyboard(OskText& text);  // text has to stay until the window is gone
    int open_connections();            // the network has to have started, and be left
    bool open() const { return window_ != nullptr; }
    bool connections_open() const;
    // While it is open, in place of show: the picture with the window over it. Waits for the next frame. False once the window is
    // gone; result has the rest.
    bool draw_window();
    // It is no longer wanted, so it goes away with the next few calls of draw_window.
    void close_window();
    // Of the last window, as OskText::answer wants it for the keyboard. Below 0: it failed.
    int result() const { return result_; }

private:
    struct Window;
    struct Records;

    int open(const Window& window);

    static const Window keyboard_, connections_;
    Pixel* picture_ = nullptr;
    std::unique_ptr<Records> records_;  // the PSP writes into them while the window is there
    const Window* window_ = nullptr;
    bool closing_ = false;
    int result_ = 0;
    void* list_ = nullptr;    // for the GE's commands, made with the first window
    uintptr_t target_ = 0;    // where the GE draws, in the video memory
};
