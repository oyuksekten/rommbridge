// TV browsing on the restricted C++ runtime. The render thread owns Browser.
// Request and Answer are copied between threads and contain no credentials.
#pragma once
#include "preview.hpp"
#include "core/include/rb/view_keys.hpp"

#include <cstdio>
#include <optional>
#include <utility>

namespace rb::tv {

template<size_t N>
struct Label {
    char value[N]{};
    constexpr Label() = default;
    Label(const char* text) { std::snprintf(value, N, "%s", text); }
    const char* c_str() const { return value; }
    bool empty() const { return !*value; }
    operator std::string_view() const { return value; }
    template<class... Args>
    void format(const char* pattern, Args... args) { std::snprintf(value, N, pattern, args...); }
};

template<class T, int N>
struct Lines {
    T items[N]{};
    int count = 0;
    int size() const { return count; }
    bool empty() const { return !count; }
    const T* begin() const { return items; }
    const T* end() const { return items + count; }
    const T& operator[](int i) const { return items[i]; }
    T& operator[](int i) { return items[i]; }
    void add(const T& value) { if (count < N) items[count++] = value; }
};

struct Shelf {
    int id = 0;
    bool ps5 = false;
    Label<160> name;
    Label<40> detail;
    std::string_view icon;
};
struct Entry {
    int id = 0, artPlatform = 0;
    Label<192> name;
    Label<40> size;
    Label<8> console;
};
struct FileRow { Label<192> text; Label<160> detail; };
struct KeyboardTitle { Label<40> title; };
struct Ordering { const char* label; const char* field; };
inline constexpr Ordering orders[] = {
    {"Name A-Z", "name"}, {"Name Z-A", "name"}, {"Newest added", "created_at"},
    {"Largest first", "fs_size_bytes"}, {"Release date", "first_release_date"}, {"Best rated", "average_rating"}
};
struct Panel {
    const char* sortName(int index) const { return orders[index].label; }
    bool grid = false;
    int sorting = -1, order = 0;
    Lines<int, 64> starts;
    Kind kind = Kind::Rows;
    Label<192> title, message;
    Label<48> detail, bar;
    Label<100> who;
    Label<200> qr;
    int cursor = -1, first = 0, total = 0;
    Lines<Shelf, 2> tiles;
    Lines<Entry, 8> cells;
    Lines<FileRow, 8> rows;
    Lines<std::pair<Key, Label<24>>, 8> keys;
    std::optional<KeyboardTitle> keyboard;
    void hint(Key key, const char* name) { keys.add({key, name}); }
};
enum class Action { None, Start, Poll, Shelves, List, Details, Disconnect };
struct Query {
    int ps4 = 0, ps5 = 0, offset = 0;
    int order = 0, focus = 0;
    char search[25]{};
};
struct Request {
    Action action = Action::None;
    preview::ServerAddress server{};
    bool ps5 = false;
    Query query{};
    int game = 0, firstFile = 0;
};
enum class Result { Ok, DeviceUnavailable, Pending, Slow, Retry, Denied, Expired, SignedOut, Invalid, Offline, RevokeFailed };
struct Answer {
    Result result = Result::Invalid;
    Panel panel{};
    int interval = 0, expires = 0;
};

class Browser {
public:
    bool active() const { return active_; }
    bool busy() const { return queued_ || sent_; }
    const Panel& view() const { return panel_; }
    const char* draft() const { return draft_; }
    int option() const { return option_; }

    // Triangle is deliberately separate from checking the server version.
    bool start(const preview::Screens& screens);
    void press(preview::Key key);
    bool submit_text(std::string_view text);
    bool take(Request& request, uint64_t now);
    void accept(const Answer& reply, uint64_t now);
    void worker_failed();
    bool tick(uint64_t now);

private:
    void submit(Request request);
    void home();
    void hints();
    bool grid_ = false;
    int order_ = 0;
    void browse(Query query);
    void files(int first);
    void leave();
    void end(const char* message);
    bool active_ = false, queued_ = false, sent_ = false, cancelling_ = false, signedIn_ = false;
    bool confirm_ = false, expired_ = false;
    uint64_t started_ = 0, expires_ = 0, interval_ = 0, nextPoll_ = 0;
    Request request_{};
    Query query_{};
    Panel panel_{}, home_{}, list_{}, beforeConfirm_{};
    char draft_[25]{};
    int option_ = 0;
};
}  // namespace rb::tv
