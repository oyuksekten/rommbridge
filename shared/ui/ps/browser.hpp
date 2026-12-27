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
struct Package {
    int game = 0, file = 0;
    uint64_t bytes = 0;
};
// Only identifiers and sizes cross the local storage boundary. Never persist
// a title, path, access token, or the result of an availability check.
struct SavedPackage { Package package; bool ps5 = false; };
struct LocalLists {
    Lines<int, 64> favorites;
    Lines<SavedPackage, 64> pending;
    uint64_t revision = 0;
};
struct Progress {
    Label<24> state;
    int file = 0, count = 0;
    uint64_t bytes = 0, total = 0;
};
struct ListStorage {
    void* context = nullptr;
    bool (*read)(void*, const char*, LocalLists&) = nullptr;
    bool (*write)(void*, const char*, LocalLists&) = nullptr;
    bool (*transfer)(void*, const char*, uint64_t, const char*, Progress&) = nullptr;
};
enum class FileState { Unchecked, Available, Changed, Retry };
struct Choice {
    Package package;
    Label<192> title;
    Label<8> console;
    Label<192> fileName{};
    FileState status = FileState::Unchecked;
};
inline void size_text(Label<40>& out, uint64_t bytes) {
    unsigned unit = 0;
    const char* const names[] = {"B", "KB", "MB", "GB", "TB"};
    uint64_t scale = 1;
    while (unit < 4 && bytes / scale >= 1024) { ++unit; scale *= 1024; }
    auto whole = static_cast<unsigned long long>(bytes / scale);
    const auto fraction = unsigned(((bytes % scale) * 10 + scale / 2) / scale);
    if (fraction == 10) ++whole;
    if (!fraction || fraction == 10) out.format("%llu %s", whole, names[unit]);
    else out.format("%llu.%u %s", whole, fraction, names[unit]);
}
struct Entry {
    Lines<Package, 8> packages;
    int chosen = 0;
    bool individual = false;
    int id = 0, artPlatform = 0;
    Label<192> name;
    Label<40> size;
    Label<8> console;
};
struct FileRow { Label<192> text; Label<160> detail; Package pkg{}; bool chosen = false; };
struct KeyboardTitle { Label<40> title; };
struct Ordering { const char* label; const char* field; };
inline constexpr int newestOrder = 2;
inline constexpr Ordering orders[] = {
    {"Name A-Z", "name"}, {"Name Z-A", "name"}, {"Newest added", "created_at"},
    {"Largest first", "fs_size_bytes"}, {"Release date", "first_release_date"}, {"Best rated", "average_rating"}
};
struct Panel {
    const char* sortName(int index) const { return orders[index].label; }
    bool grid = false;
    int selected = 0;
    int percent = -1;
    enum class HomeRow { Consoles, Recent, Selection, Favorites };
    int favorites = 0;
    bool favorite = false, favoritesPage = false, durable = false;
    HomeRow homeRow = HomeRow::Consoles;
    int sorting = -1, order = 0;
    Lines<int, 64> starts;
    Kind kind = Kind::Rows;
    Label<192> title, message;
    Label<72> detail, bar;
    Label<100> who;
    int gameId = 0, artPlatform = 0;
    Label<8> console;
    Label<512> summary;
    Label<200> qr;
    int cursor = -1, first = 0, total = 0;
    Lines<Shelf, 2> tiles;
    Lines<Entry, 8> cells;
    Lines<FileRow, 8> rows;
    Lines<std::pair<Key, Label<24>>, 8> keys;
    std::optional<KeyboardTitle> keyboard;
    void hint(Key key, const char* name) { keys.add({key, name}); }
};
enum class Action { None, Start, Poll, Shelves, List, Details, CheckFile, Disconnect };
struct Query {
    int ps4 = 0, ps5 = 0, offset = 0;
    int order = 0, focus = 0;
    char search[25]{};
    int favoriteTotal = 0;
    Lines<int, 8> ids;
};
struct Request {
    Action action = Action::None;
    preview::ServerAddress server{};
    bool ps5 = false;
    Query query{};
    int game = 0, firstFile = 0;
    Package expected{};
};
enum class Result { Ok, DeviceUnavailable, Pending, Slow, Retry, Denied, Expired, SignedOut, Invalid, Offline, RevokeFailed };
struct Answer {
    Result result = Result::Invalid;
    Panel panel{};
    int interval = 0, expires = 0;
};

// These are validated display pages, scoped to a single authenticated session.
// Keep the large backing store outside Browser and off the console's thread stack.
struct PageCache {
    struct Page { Request key; Panel panel; };
    static constexpr int capacity = 64;
    Page pages[capacity]{};
    int count = 0, next = 0;
    void clear() {
        static constexpr Page blank{};
        for (int i = 0; i < count; ++i) pages[i] = blank;
        count = next = 0;
    }
    Page* find(const Request& job) {
        if (job.query.favoriteTotal) return nullptr;
        for (int i = 0; i < count; ++i) {
            const auto& key = pages[i].key;
            const auto& a = key.query;
            const auto& b = job.query;
            if (job.action != key.action || a.ps4 != b.ps4 || a.ps5 != b.ps5) continue;
            if (job.action == Action::List && a.offset == b.offset && a.order == b.order &&
                std::strcmp(a.search, b.search) == 0) return &pages[i];
            if (job.action == Action::Details && key.game == job.game && key.firstFile == job.firstFile)
                return &pages[i];
        }
        return nullptr;
    }
    void save(const Request& job, const Panel& panel) {
        if (job.query.favoriteTotal || (job.action != Action::List && job.action != Action::Details)) return;
        Page* page = find(job);
        if (!page) {
            page = &pages[next];
            next = (next + 1) % capacity;
            if (count < capacity) ++count;
        }
        page->key = job;
        page->panel = panel;
    }
};

class Browser {
public:
    void storage(ListStorage api) { storage_ = api; }
    void cache(PageCache& storage) { pages_ = &storage; }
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
    int favoriteIndex(int id) const;
    void toggleFavorite(int id);
    void favorites(int index);
    void restoreLists();
    bool saveLists(LocalLists&);
    void savePending();
    bool monitor_ = false;
    int reviewIndex_ = 0;
    Progress progress_{};
    uint64_t lastProgress_ = 0, progressTime_ = 0;
    void transfers(const char* action);
    void transferKey(preview::Key);
    ListStorage storage_{};
    LocalLists local_{};
    preview::ServerAddress origin_{};
    bool durable_ = false;
    PageCache* pages_ = nullptr;
    bool cacheOn_ = true, loading_ = false, cancelLoad_ = false, clearPending_ = false, cached_ = false;
    void show(const Panel&);
    void settings(int cursor, const char* message = nullptr);
    void settingsKey(preview::Key key);
    void loaded(const Answer&);
    void hints();
    int find(const Package&) const;
    void remove(int index);
    void mark();
    void select();
    int checking_ = -1;
    bool stopChecks_ = false;
    void checkNext();
    void checkedFile(const Answer&);
    void review(int index);
    void reviewKey(preview::Key key);
    Lines<Choice, 64> chosen_;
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
