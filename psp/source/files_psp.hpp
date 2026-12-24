#pragma once
#include "rb/files.hpp"

#include "../../core/source/lock.hpp"
#include "disk.hpp"

#include <atomic>
#include <map>
#include <memory>

// The Files of the PSP, for any number of threads. The drive can be taken out and put back at any time, and files that are open
// no longer work after that or after the PSP slept: they are opened again when nothing is lost.
// As on the PS3, write_atomic takes several steps, and the next call for that file finishes or undoes what is left of them.
// rename works only within one folder, and refuses a name that differs only in its capitals.
class PspFiles final : public rb::Files {
public:
    ~PspFiles() override;

    bool exists(const std::string& path) override;
    rb::FileResult size(const std::string& path, uint64_t& bytes) override;
    rb::FileResult read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) override;
    bool write_atomic(const std::string& path, std::string_view content) override;
    bool append(const std::string& path, std::string_view data) override;
    bool flush(const std::string& path) override;
    // After it, data that was lost counts as forgotten too: look at a file's size before you go on with it.
    void drop() override;
    bool truncate(const std::string& path, uint64_t bytes) override;
    bool rename(const std::string& from, const std::string& to) override;
    bool remove(const std::string& path) override;
    bool remove_folder(const std::string& path) override;
    rb::FileResult free_bytes(const std::string& path, uint64_t& bytes) override;
    rb::FileResult list(const std::string& folder, std::vector<std::string>& names) override;

    // Whether the games' drive is there. It doesn't wait for another call: while one is at work, this is the last answer.
    bool present();

private:
    // One file stays open for each, because reads and appends come in small pieces.
    struct Open {
        std::string path;
        int handle = -1;
        bool is(const std::string& other) const;
    };
    // The PSP reads and writes these fast.
    struct Block {
        alignas(64) char bytes[64 << 10];
    };
    // Holds the lock.
    class Turn;

    bool there(const std::string& path);
    disk::Error look(const std::string& path, disk::Info& info);
    rb::FileResult nothing_at(const std::string& path);
    bool settle(const std::string& path);
    bool replace(const std::string& path, std::string_view content);
    bool write_new(const std::string& path, std::string_view content);
    bool make_folders_for(const std::string& path);
    bool open_or_create(const std::string& path, disk::Mode mode, int& handle);
    disk::Error names_in(const std::string& folder, std::vector<std::string>& names);
    bool open_reader(const std::string& path, rb::FileResult& problem);
    bool write_out();
    bool write_again(size_t size);
    void note(uint64_t size);
    bool lost(const std::string& path) const;
    bool close_writer();
    void close_reader();
    bool let_go(const std::string& path);
    char* block();

    rb::Lock lock_;
    std::atomic<int> working_ = 0;  // calls that have the lock or wait for it
    std::atomic<bool> there_ = true;  // the games' drive, when it was last looked at
    Open reader_, writer_;
    std::unique_ptr<Block> block_;   // for reads and write_atomic
    std::unique_ptr<Block> buffer_;  // appended, but not written yet
    size_t used_ = 0;
    uint64_t written_ = 0;  // the size of writer_'s file, without the buffer
    // Files that were appended to and not flushed since, by name_key: the size that they must have, or lostData when some of it
    // couldn't be written. Then flush and rename fail until the file is cut.
    static constexpr uint64_t lostData = UINT64_MAX;
    std::map<std::string, uint64_t> unsure_;
    std::map<std::string, uint64_t>::node_type node_;  // writer_'s for unsure_, made while there is memory: noting must not fail
};
