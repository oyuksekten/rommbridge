// Offline PS4 and PS5 screen test. No server, files, installer or background work.
#pragma once
#include <cstdint>
#include <string_view>

namespace rb::preview {

enum class Page { Home, Library, Downloads, Installed, Settings };
enum class Key { Up, Down, Left, Right, Cross, Circle, Options, Other };
enum class Method { Stream, SaveFirst };

struct Game {
    const char* title;
    const char* platform;
    unsigned gib;
};
inline constexpr Game samples[] = {
    {"Lighthouse", "PS4", 8}, {"Orbital Trail", "PS4", 16}, {"Paper Mountains", "PS4", 24},
    {"Signal Valley", "PS5", 36}, {"Sunset Circuit", "PS5", 64}, {"Tidal Echoes", "PS5", 12},
};
inline constexpr int sampleCount = sizeof samples / sizeof samples[0];

struct Choice {
    int game;
    Method method;
    bool keep;
};

class Screens {
public:
    constexpr explicit Screens(bool ps5) : games_(ps5 ? sampleCount : 3) {}

    // True only for a request to leave the app.
    bool press(Key key);
    Page page() const { return page_; }
    bool in_menu() const { return menu_; }
    bool details() const { return details_; }
    int row() const { return row_; }
    int rows() const;
    int count() const { return count_; }
    const Choice& choice(int index) const { return queue_[index]; }
    Method method() const { return method_; }
    bool keep() const { return keep_; }
    bool queued(int game) const;
    // For an existing entry show the choices made when it was added.
    Choice for_game(int game) const;

private:
    void open(Page page);
    int games_;
    Page page_ = Page::Home;
    bool menu_ = true, details_ = false;
    int row_ = 0;
    Method method_ = Method::Stream;
    bool keep_ = false;
    Choice queue_[sampleCount]{};
    int count_ = 0;
};

}  // namespace rb::preview
