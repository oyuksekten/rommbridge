#pragma once
#include "rb/files.hpp"

#include "../../core/source/lock.hpp"
#include "disk.hpp"

#include <atomic>
#include <memory>
#include <set>

// The Files of the PS3, for any number of threads. lv2 can't replace a file by renaming another one to its name, so
// write_atomic takes several steps, and the next call for that file finishes or undoes what a power loss left of them.
class Ps3Files final : public rb::Files {
public:
    ~Ps3Files() override;

    bool exists(const std::string& path) override;
    rb::FileResult size(const std::string& path, uint64_t& bytes) override;
    rb::FileResult read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) override;
    bool write_atomic(const std::string& path, std::string_view content) override;
    bool append(const std::string& path, std::string_view data) override;
    bool flush(const std::string& path) override;
    void drop() override;
    bool truncate(const std::string& path, uint64_t bytes) override;
    bool rename(const std::string& from, const std::string& to) override;
    bool remove(const std::string& path) override;
    bool remove_folder(const std::string& path) override;
    rb::FileResult free_bytes(const std::string& path, uint64_t& bytes) override;
    rb::FileResult list(const std::string& folder, std::vector<std::string>& names) override;
    rb::FileResult list_kinds(const std::string& folder, std::vector<rb::Listed>& found) override;

    // The longest write_atomic and the longest flush since the last call, in milliseconds.
    struct Slowest {
        uint64_t atomic, flush;
    };
    Slowest slowest();

private:
    // One file stays open for each, because reads and appends come in small pieces.
    struct Open {
        std::string path;
        int handle = -1;
        bool is(const std::string& other) const { return handle >= 0 && path == other; }
    };

    static bool settle(const std::string& path);
    static bool replace(const std::string& path, std::string_view content);
    static rb::FileResult nothing_at(const std::string& path);
    static bool open_or_create(const std::string& path, disk::Mode mode, int& handle);
    static bool sync_file(const std::string& path);
    bool write_out();
    bool close_writer();
    void close_reader();
    bool let_go(const std::string& path);

    rb::Lock lock_;
    Open reader_, writer_;
    std::unique_ptr<char[]> buffer_;  // appended, but not written yet
    size_t used_ = 0;
    std::set<std::string> lost_;  // files whose appended data couldn't be written. flush and rename fail until they are cut
    std::set<std::string>::node_type writers_;  // for lost_, made while there is memory: noting it must not fail
    std::atomic<uint64_t> slowestAtomic_ = 0, slowestFlush_ = 0;
};
