// app.log: times and memory of this run, for finding out why something is slow or hangs. Only fixed words and numbers, never an
// address, a name, a code or a token.
//
// The start's trace: until the hang when the PS button is pressed early is found, the start says each of its steps with step().
// To remove it: the calls of step(), step() itself, init_screen_step and init_screen_value in shared/ps3/rsxutil, and what main.cpp
// marks with "trace".
#pragma once
#include "../../core/source/lock.hpp"
#include "disk.hpp"
#include "old_log.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

// The pictures thread writes it, so that a busy disk doesn't hold up the screen. The start does before that thread is there, and
// the main thread at the end. What is needed after a hang goes in with event: it is flushed too, or it could be gone when the PS3
// is switched off.
// add never throws: when the memory is short, the line is left out.
class Log {
public:
    Log() = default;  // without a file
    Log(std::string path, std::string old) : path_(std::move(path)), old_(std::move(old)) {}
    ~Log() { close(); }
    Log(const Log&) = delete;
    Log& operator=(const Log&) = delete;

    // Only for texts without anything of the player's.
    void add(const char* text) {
        const char* number = std::strrchr(text, ' ');
        char what[100];
        if (!number) return;
        std::snprintf(what, sizeof what, "%.*s", static_cast<int>(number - text), text);
        add(what, std::strtol(number, nullptr, 10));
    }
    // False when it was left out.
    bool add(const char* what, long long value, bool flush = false) {
        if (!lock_.ready()) return true;
        char line[120];
        std::snprintf(line, sizeof line, "%7lld ms  %s %lld\n", static_cast<long long>(now() - start_), what, value);
        const std::lock_guard<rb::Lock> guard(lock_);
        try {
            waiting_ += line;
            flush_ |= flush;
        } catch (const std::exception&) {
            return false;
        }
        return true;
    }
    void event(const char* what, long long value) { add(what, value, true); }
    // A step of the start, counted. On the drive when this returns: when the step hangs, the log ends with it.
    void step(const char* what) {
        event(what, ++steps_);
        write();
    }
    void write() {
        if (path_.empty() || !lock_.ready() || !fileLock_.ready()) return;
        const std::lock_guard<rb::Lock> writing(fileLock_);
        std::string text;
        bool flush = false;
        {
            const std::lock_guard<rb::Lock> guard(lock_);
            text.swap(waiting_);
            std::swap(flush, flush_);
        }
        if (!text.empty() && open()) {
            const bool written = disk::write(file_, text.data(), text.size());
            if (flush) disk::sync(file_);
            if (!written) close();
        }
        if (!starting_) close();
    }
    // The start is over: from the next write on the file is open only while it is written.
    void started() { starting_ = false; }
    int64_t began() const { return start_; }

private:
    static int64_t now() { return static_cast<int64_t>(disk::milliseconds()); }
    bool open() {
        if (file_ >= 0) return true;
        if (!keptOld_) keep_old_log(path_, old_);
        keptOld_ = true;
        if (disk::open(path_, begun_ ? disk::Mode::Append : disk::Mode::Replace, file_) != disk::Error::None) {
            file_ = -1;
            return false;
        }
        return begun_ = true;
    }
    void close() {
        if (file_ >= 0) disk::close(std::exchange(file_, -1));
    }

    const std::string path_, old_;
    const int64_t start_ = now();
    rb::Lock lock_, fileLock_;
    std::string waiting_;  // under lock_
    bool flush_ = false;   // under lock_: whether waiting_ has an event
    std::atomic<int> steps_{0};
    std::atomic<bool> starting_{true};
    // Under fileLock_:
    int file_ = -1;
    bool begun_ = false, keptOld_ = false;
};
