// app.log: times and memory of this run, for finding out why something is slow or hangs. Only fixed words and numbers, never an
// address, a name, a code or a token.
//
// The start's trace: until the hang when the PS button is pressed early is found, the start says each of its steps with step().
// To remove it: the calls of step(), step() itself, init_screen_step and init_screen_value in shared/ps3/rsxutil, app.old2.log, and
// what main.cpp marks with "trace".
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
// add never throws: when the memory is short, or the drive has refused so much that the text would be too long, the line is left out.
class Log {
public:
    Log() = default;  // without a file
    // old and older: where the logs of the two runs before are kept.
    Log(std::string path, std::string old, std::string older)
        : path_(std::move(path)), old_(std::move(old)), older_(std::move(older)) {}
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
        new_ = true;  // also when this one is left out: the drive may take the others now
        if (waiting_.size() + std::strlen(line) > mostWaiting) return false;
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
            // After an error only with something new, so that a drive that refuses isn't asked all the time.
            if (std::exchange(new_, false)) {
                text.swap(waiting_);
                std::swap(flush, flush_);
            }
        }
        if (!text.empty() && !put(text, flush)) {
            close();
            keep(std::move(text), flush);
        }
        if (!starting_) close();
    }
    // The start is over: from the next write on the file is open only while it is written.
    void started() { starting_ = false; }
    int64_t began() const { return start_; }

private:
    static int64_t now() { return static_cast<int64_t>(disk::milliseconds()); }
    static constexpr size_t mostWaiting = 16 << 10;

    bool put(const std::string& text, bool flush) {
        return open() && disk::write(file_, text.data(), text.size()) && (!flush || disk::sync(file_));
    }
    // For the next write. What the drive did take of it is then in the file twice.
    void keep(std::string text, bool flush) {
        const std::lock_guard<rb::Lock> guard(lock_);
        flush_ |= flush;
        try {
            text += waiting_;
        } catch (const std::exception&) {
            // The older lines say more: the newer ones are left out.
        }
        if (text.size() > mostWaiting) text.resize(text.rfind('\n', mostWaiting - 1) + 1);
        waiting_ = std::move(text);
    }
    bool open() {
        if (file_ >= 0) return true;
        if (!std::exchange(keptOld_, true)) keep_old_log(path_, old_, older_);
        // Never emptied: when the log of the run before couldn't be moved, this one follows it.
        if (disk::open(path_, disk::Mode::Append, file_) != disk::Error::None) {
            file_ = -1;
            return false;
        }
        return true;
    }
    void close() {
        if (file_ >= 0) disk::close(std::exchange(file_, -1));
    }

    const std::string path_, old_, older_;
    const int64_t start_ = now();
    rb::Lock lock_, fileLock_;
    // Under lock_:
    std::string waiting_;
    bool flush_ = false;  // waiting_ has an event
    bool new_ = false;    // add was called since the last write
    // Under none:
    std::atomic<int> steps_{0};
    std::atomic<bool> starting_{true};
    // Under fileLock_:
    int file_ = -1;
    bool keptOld_ = false;
};
