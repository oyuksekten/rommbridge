// Sample library and simulated queue. Settings also offers a check before opening the separate read-only browser.
#pragma once
#include "server.hpp"
#include <cstdint>
#include <cstring>
#include <string_view>

namespace rb::preview {

enum class Page { Home, Library, Downloads, Installed, Settings };
enum class Key { Up, Down, Left, Right, Cross, Circle, Options, Square, Triangle, View, Sort, L1, R1, L2, R2, Other };
// Shared controller keyboard for TV searches. The caller handles submit and cancel.
inline void edit_search(Key key, char (&draft)[25], int& option) {
    const int length = std::strlen(draft);
    if (key == Key::Square && length) draft[length - 1] = 0;
    if (key == Key::Cross && length < 24) {
        draft[length] = option == 26 ? ' ' : char('A' + option);
        draft[length + 1] = 0;
    }
    if (key == Key::Left && option % 9) --option;
    if (key == Key::Right && option % 9 != 8) ++option;
    if (key == Key::Up && option >= 9) option -= 9;
    if (key == Key::Down && option < 18) option += 9;
}

enum class Method { Stream, SaveFirst };
enum class Card { None, Actions, Remove, Search, Server };

struct Game {
    const char* title;
    unsigned gib;
};
// Alphabetical within each console. Only sample data uses these fixed page sizes.
inline constexpr Game samples[] = {
    {"Amber Road", 8}, {"Brick Harbor", 12}, {"Cloud Courier", 16}, {"Copper Canyon", 7}, {"Garden Heist", 9},
    {"Iron Tide", 24}, {"Lighthouse", 8}, {"Orbital Trail", 16}, {"Paper Mountains", 24}, {"Velvet Kart", 6},
    {"Beacon Hill", 32}, {"Copper Detective", 14}, {"Crystal Tower", 20}, {"Deep Signal", 19}, {"Night Ferry", 25},
    {"Signal Valley", 36}, {"Sunset Circuit", 64}, {"Tidal Echoes", 12}, {"Winter Cup", 34}, {"Zero Hour", 18},
};
inline constexpr int sampleCount = sizeof samples / sizeof samples[0], perConsole = sampleCount / 2;
inline constexpr const char* platforms[] = {"PlayStation 4", "PlayStation 5"};
inline constexpr const char* menuNames[] = {"Home", "Downloads", "Installed", "Settings"};
inline constexpr Page pages[] = {Page::Home, Page::Downloads, Page::Installed, Page::Settings};

struct Choice {
    int game;
    Method method;
    bool keep;
    bool update = true, extra = false, paused = false;
    unsigned elapsed = 0;
    unsigned size() const { return samples[game].gib + update + extra; }
    // One simulated GiB takes four seconds.
    unsigned duration() const { return size() * 4; }
    bool done() const { return elapsed == duration(); }
};

class Screens {
public:
    void connection(ServerAddress address = {}) {
        open(Page::Settings);
        server_ = address;
        check_ = {};
    }
    constexpr explicit Screens(bool ps5, bool pairing = true) : consoles_(ps5 ? 2 : 1), pairing_(pairing) {}
    void press(Key key);
    bool submit_text(std::string_view text);
    void advance(unsigned seconds);
    Page page() const { return page_; }
    bool in_menu() const { return menu_; }
    int menu_row() const { return menuRow_; }
    int console() const { return console_; }
    int consoles() const { return consoles_; }
    int row() const { return row_; }
    int rows() const;
    int game(int index) const { return results_[index]; }
    int current() const { return results_[row_]; }
    bool list() const { return list_; }
    bool reverse() const { return reverse_; }
    int details() const { return details_; }  // game index, -1 when closed
    int field() const { return field_; }
    Card card() const { return card_; }
    int option() const { return option_; }
    const char* query() const { return query_; }
    bool search_all() const { return all_; }
    bool selected(int id) const { return selected_[id]; }
    int selected_count() const;
    unsigned selected_size() const;
    int queued(int id) const;
    int count() const { return count_; }
    int running() const;
    const Choice& choice(int i) const { return queue_[i]; }
    Choice for_game(int id) const;
    Method method() const { return method_; }
    bool keep() const { return keep_; }
    const ServerEditor& editor() const { return editor_; }
    const ServerAddress& server() const { return server_; }
    const CheckResult& check() const { return check_; }
    bool can_pair() const { return pairing_ && check_.state == CheckState::Ready; }
    bool checking() const { return check_.state == CheckState::Queued || check_.state == CheckState::Checking; }
    bool take_check(ServerAddress& target);
    void checked(CheckResult result);
    bool installed(int id) const { return installed_[id]; }
    int installed_game(int index) const;

    const char* draft() const { return draft_; }
    Choice detail_choice() const { return edit_; }

private:
    void open(Page page);
    void library(bool all);
    void filter();
    void add(int id);
    void action(Key key);
    void search(Key key);
    void edit_server(Key key);
    ServerEditor editor_{};
    ServerAddress server_{};
    CheckResult check_{};
    int consoles_, console_ = 0;
    Page page_ = Page::Home;
    int menuRow_ = 0, row_ = 0, details_ = -1, field_ = 0;
    bool pairing_;
    bool menu_ = false, list_ = false, reverse_ = false, all_ = false;
    Card card_ = Card::None;
    int option_ = 0;
    char query_[25]{}, draft_[25]{};
    int results_[sampleCount]{}, matches_ = 0;
    bool selected_[sampleCount]{}, installed_[sampleCount]{};
    Method method_ = Method::Stream;
    bool keep_ = false;
    Choice edit_{}, queue_[sampleCount]{}, finished_[sampleCount]{};
    int count_ = 0;
};

}  // namespace rb::preview
