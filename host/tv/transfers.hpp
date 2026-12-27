#pragma once
// Host-only transfer worker. A trusted provider rechecks metadata and pins the
// source version. A queued ID is never a path or permission to fetch a URL.
#include "lists_wire.hpp"
#include "rb/stream_server.hpp"
#include <algorithm>
#include <condition_variable>
#include <fcntl.h>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace rb::host {
class Transfers {
public:
    using Resolve = std::function<FetchEnd(const tv::SavedPackage&, StreamSource&, const std::atomic<bool>&)>;
private:
    std::thread worker_;
    std::mutex lock_;
    std::condition_variable changed_;
    std::atomic<bool> stop_{false};
    bool pause_ = false, running_ = false;
    std::string state_ = "IDLE";
    uint64_t done_ = 0, total_ = 0;
    int index_ = 0, count_ = 0;
    std::string host_;

    bool checkpoint() {
        std::unique_lock guard(lock_);
        if (pause_) {
            state_ = "PAUSED";
            changed_.wait(guard, [&] { return !pause_ || stop_; });
        }
        if (stop_) return false;
        state_ = "RUNNING";
        return true;
    }
    struct Partial {
        std::string path;
        int fd = -1;
        ~Partial() {
            if (fd >= 0) close(fd);
            if (!path.empty()) unlink(path.c_str());
        }
    };
    FetchEnd transfer(const tv::SavedPackage& item, const std::string& folder, const Resolve& resolve) {
        StreamSource source;
        auto result = resolve(item, source, stop_);
        if (result != FetchEnd::Complete) return result;
        if (!source.fetch || source.size != item.package.bytes) return FetchEnd::Changed;
        const auto final = folder + "/" + std::to_string(item.package.file) + ".bin";
        const auto temp = final + ".part";
        int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) return FetchEnd::SinkFailed;
        Partial partial{temp, fd};
        uint64_t offset = 0;
        while (offset < source.size) {
            if (!checkpoint()) return FetchEnd::Stopped;
            const auto end = offset + std::min<uint64_t>(source.size - offset, 1024 * 1024);
            bool failed = false;
            result = source.fetch(offset, end, [&](const char* data, size_t length) {
                if (stop_) return false;
                if (failed || length > end - offset) { failed = true; return false; }
                while (length) {
                    const auto n = write(fd, data, length);
                    if (n < 0 && errno == EINTR) continue;
                    if (n <= 0) { failed = true; return false; }
                    offset += n;
                    data += n;
                    length -= n;
                    std::lock_guard guard(lock_);
                    done_ += n;
                }
                return true;
            }, stop_);
            if (stop_) return FetchEnd::Stopped;
            if (failed) return FetchEnd::SinkFailed;
            if (result != FetchEnd::Complete) return result;
            if (offset != end) return FetchEnd::Changed;
        }
        if (fsync(fd)) return FetchEnd::SinkFailed;
        partial.fd = -1;
        if (close(fd)) return FetchEnd::SinkFailed;
        if (!checkpoint()) return FetchEnd::Stopped;
        if (link(temp.c_str(), final.c_str())) return FetchEnd::SinkFailed;
        return FetchEnd::Complete;
    }
    void run(const tv::LocalLists& batch, const Resolve& resolve) {
        FetchEnd result = FetchEnd::Stopped;
        if (checkpoint()) {
            char folder[] = "transfer-XXXXXX";
            if (!mkdtemp(folder)) result = FetchEnd::SinkFailed;
            else for (const auto& item : batch.pending) {
                if (!checkpoint()) { result = FetchEnd::Stopped; break; }
                {
                    std::lock_guard guard(lock_);
                    ++index_;
                }
                result = transfer(item, folder, resolve);
                if (result != FetchEnd::Complete) break;
            }
        }
        std::lock_guard guard(lock_);
        switch (result) {
            case FetchEnd::Complete: state_ = "DONE"; break;
            case FetchEnd::Stopped: state_ = "CANCELLED"; break;
            case FetchEnd::Changed: state_ = "CHANGED"; break;
            case FetchEnd::SinkFailed: state_ = "STORAGE"; break;
            case FetchEnd::Missing: state_ = "MISSING"; break;
            case FetchEnd::Unauthorized: state_ = "SIGNED_OUT"; break;
            default: state_ = "FAILED"; break;
        }
        running_ = false;
    }
public:
    ~Transfers() {
        {
            std::lock_guard guard(lock_);
            stop_ = true;
            changed_.notify_all();
        }
        if (worker_.joinable()) worker_.join();
    }
    bool busy() {
        std::lock_guard guard(lock_);
        return running_;
    }
    // Prepare a checked snapshot. Starting it requires a separate Resume.
    bool prepare(const std::string& host, tv::LocalLists batch, Resolve resolve) {
        if (busy() || !resolve || batch.pending.empty()) return false;
        if (worker_.joinable()) worker_.join();
        std::lock_guard guard(lock_);
        host_ = host;
        done_ = total_ = 0;
        index_ = 0;
        count_ = batch.pending.size();
        for (const auto& item : batch.pending) total_ += item.package.bytes;
        stop_ = false;
        pause_ = running_ = true;
        state_ = "PAUSED";
        try {
            worker_ = std::thread([this, batch, resolve = std::move(resolve)] {
                try { run(batch, resolve); }
                catch (...) {
                    std::lock_guard guard(lock_);
                    state_ = "FAILED";
                    running_ = false;
                }
            });
        } catch (...) {
            state_ = "FAILED";
            running_ = false;
            return false;
        }
        return true;
    }
    std::string control(std::string_view host, std::string_view command) {
        std::lock_guard guard(lock_);
        if (host != host_) return "RB3 ERROR";
        if (command == "STATUS")
            return "RB3 " + state_ + " " + std::to_string(index_) + " " + std::to_string(count_) +
                   " " + std::to_string(done_) + " " + std::to_string(total_);
        if (!running_ || stop_) return "RB3 ERROR";
        if (command == "PAUSE") pause_ = true;
        else if (command == "RESUME") pause_ = false;
        else if (command == "CANCEL") stop_ = true;
        else return "RB3 INVALID";
        changed_.notify_all();
        return "RB3 OK";
    }
};
}
