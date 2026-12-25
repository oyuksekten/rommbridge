// The app's log: times, sizes and error numbers, for finding out later why something was slow or failed. Never an address, a name,
// a code or a token: `what` is always a text of the app's own. disk.hpp is all that it needs of the console.
#pragma once
#include "../../core/source/lock.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

inline constexpr size_t longestLog = 128 << 10;    // then it becomes the old one, and a new one begins
inline constexpr size_t longestWaiting = 16 << 10;  // that waits to be written, for example while the stick is out

class Log {
public:
    // milliseconds: since the app's start. The file of the run before is kept as `old`.
    Log(std::string path, std::string old, std::function<int64_t()> milliseconds)
        : path_(std::move(path)), old_(std::move(old)), milliseconds_(std::move(milliseconds)) {}

    // For any thread. It neither waits for the stick nor throws: without memory or room the line is left out.
    void add(const char* what, long long value);
    void add(const std::string& text) { add(text.c_str()); }
    void add(const char* text);
    // A slow step of the start, counted. On the stick when this returns: when the step hangs, the log ends with it. For the start only,
    // because it waits for the stick.
    void step(const char* what);

    // For a thread of its own, because a stick can take seconds. Writes what waits. A stick that is out gets it later.
    void write();
    // Before the PSP sleeps: writes what waits, and leaves the stick alone until resume.
    void pause();
    void resume();

private:
    void write_now();
    bool start_file();
    bool put(int file, const char* text, size_t length);

    const std::string path_, old_;
    const std::function<int64_t()> milliseconds_;
    rb::Lock lock_, fileLock_;
    std::string waiting_;  // under lock_
    int leftOut_ = 0;      // under lock_: lines
    int steps_ = 0;        // only the start's thread uses it
    // Under fileLock_:
    bool paused_ = false;
    bool begun_ = false;   // this run has its file
    size_t size_ = 0;      // of the file
    alignas(64) char block_[4096];  // what disk::write takes
};
