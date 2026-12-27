#include "log.hpp"

#include "disk.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>

void Log::add(const char* what, long long value) {
    char text[200];
    std::snprintf(text, sizeof text, "%s %lld", what, value);
    add(text);
}

void Log::add(const char* text) {
    if (!lock_.ready()) return;
    char line[240];
    const long long ms = milliseconds_();
    int length = std::snprintf(line, sizeof line, "%7lld.%03lld  %s\n", ms / 1000, ms % 1000, text);
    if (length >= static_cast<int>(sizeof line)) {
        length = static_cast<int>(sizeof line) - 1;
        line[length - 1] = '\n';
    }
    const std::lock_guard<rb::Lock> guard(lock_);
    try {
        if (waiting_.size() + static_cast<size_t>(length) > longestWaiting) ++leftOut_;
        else waiting_.append(line, static_cast<size_t>(length));
    } catch (const std::bad_alloc&) {
        ++leftOut_;
    }
}

void Log::step(const char* what) {
    add(what, ++steps_);
    write();
}

// Makes room for a new file, and keeps the one that is there.
bool Log::start_file() {
    disk::Info info;
    const disk::Error found = disk::info(path_, info);
    if (found == disk::Error::Other) return false;
    if (found == disk::Error::None) {
        disk::remove_file(old_);
        if (disk::rename(path_, old_) != disk::Error::None) disk::remove_file(path_);
    }
    size_ = 0;
    return true;
}

bool Log::put(int file, const char* text, size_t length) {
    while (length > 0) {
        const size_t part = std::min(length, sizeof block_);
        std::memcpy(block_, text, part);
        if (!disk::write(file, block_, part)) return false;
        text += part;
        length -= part;
    }
    return true;
}

void Log::write_now() {
    std::string text;
    int leftOut = 0;
    {
        const std::lock_guard<rb::Lock> guard(lock_);
        text.swap(waiting_);
        std::swap(leftOut, leftOut_);
    }
    if (text.empty() && leftOut == 0) return;
    int file = -1;
    bool written = false;
    if ((begun_ && size_ < longestLog) || start_file()) {
        if (disk::open(path_, disk::Mode::Append, file) == disk::Error::None) {
            begun_ = true;
            char line[60] = "";
            const int length = leftOut > 0 ? std::snprintf(line, sizeof line, "lines left out: %d\n", leftOut) : 0;
            written = put(file, text.data(), text.size()) && put(file, line, static_cast<size_t>(length));
            written = disk::close(file) && written;
            // What a crash or an empty battery follows is wanted most.
            if (written) disk::sync(path_.substr(0, path_.find(':') + 1));
            if (written) size_ += text.size() + static_cast<size_t>(length);
        }
    }
    if (written) return;
    const std::lock_guard<rb::Lock> guard(lock_);
    leftOut_ += leftOut;
    if (text.size() + waiting_.size() > longestWaiting) {
        ++leftOut_;
        return;
    }
    try {
        waiting_.insert(0, text);
    } catch (const std::bad_alloc&) {
        ++leftOut_;
    }
}

void Log::write() {
    if (!lock_.ready() || !fileLock_.ready()) return;
    const std::lock_guard<rb::Lock> guard(fileLock_);
    if (!paused_) write_now();
}

void Log::pause() {
    if (!lock_.ready() || !fileLock_.ready()) return;
    const std::lock_guard<rb::Lock> guard(fileLock_);
    if (!paused_) write_now();
    paused_ = true;
}

void Log::resume() {
    if (!fileLock_.ready()) return;
    const std::lock_guard<rb::Lock> guard(fileLock_);
    paused_ = false;
}
