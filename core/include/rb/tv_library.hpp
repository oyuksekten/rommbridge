// Read-only TV library. Use on one worker, passing copies of view() to the renderer.
// Operations may perform HTTPS requests. Credentials never belong to a View.
#pragma once
#include "rb/app.hpp"
#include "rb/romm.hpp"

namespace rb::tv {

class Library {
public:
    explicit Library(Http& http, PairDevice device) : http_(http), device_(device) {}
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    // now is monotonic time in seconds. The caller supplies the installation's stable random ID.
    Api connect(std::string origin, std::string installId, uint64_t now);
    void tick(uint64_t now);
    void key(Key);
    void search(std::string text);
    Api disconnect();
    const View& view() const { return view_; }
    static constexpr int pageSize = 8;

private:
    void clear();
    void stopped(const char* reason);
    void failure(Api);
    void home();
    void show_home();
    void browse(RomQuery, int offset);
    void details();
    void show_files();
    Http& http_;
    PairDevice device_;
    Account account_{};
    PairCode pairing_{};
    uint64_t started_ = 0, lastPoll_ = 0, interval_ = 0;
    View view_, list_;
    std::vector<Platform> platforms_;
    int tile_ = 0;
    RomQuery query_{};
    Rom game_{};
    int file_ = 0;
};

}  // namespace rb::tv
