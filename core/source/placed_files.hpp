// What this app has put on the memory stick, with its sizes. RomM knows only the size of a zip, not that of the game in it, so without
// this a game that was unpacked couldn't be told from another file with its name. The queue knows it as long as the download is in its
// list; this keeps it after that, in one small file on the app's drive. Nothing in it says which server it is about.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"
#include "rb/queue.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// For one thread. Uses the drive only when it is told or asked something for the first time, and to save.
class PlacedFiles {
public:
    static constexpr size_t most = 2000;  // the oldest ones go
    PlacedFiles(Files& files, std::string path) : files_(files), path_(std::move(path)) {}

    // A path has only the newest one. What is known already changes nothing.
    void learn(const PlacedFile&);
    void forget(std::string_view path);
    // Writes what is new. When it can't, or the file couldn't be read, the next call tries again: what was there is never lost.
    void save();
    bool saved() const { return !changed_; }
    // Whether this app has put a file of this size there, for this game.
    bool has(const PlacedFile&);

private:
    struct One {
        std::string server;  // see server_mark
        int rom = 0;
        uint64_t bytes = 0;
        std::string path = {};
        bool operator==(const One&) const = default;
    };
    static std::string line_of(const One&);
    static bool from_line(std::string_view, One&);
    void read();

    Files& files_;
    const std::string path_;
    std::vector<One> all_;  // the newest one last
    std::vector<std::string> gone_;  // forgotten before the file could be read
    bool read_ = false, changed_ = false;
};

}  // namespace rb
#endif
