#pragma once
#include "rb/files.hpp"

#include "../../core/source/lock.hpp"
#include "disk.hpp"

#include <atomic>
#include <map>
#include <memory>
#include <optional>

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
    // After it, data that was lost counts as forgotten too: go on only from what was flushed.
    void drop() override;
    bool append_at(const std::string& path, uint64_t position, std::string_view data) override;
    bool rename(const std::string& from, const std::string& to) override;
    bool remove(const std::string& path) override;
    bool remove_folder(const std::string& path) override;
    rb::FileResult free_bytes(const std::string& path, uint64_t& bytes) override;
    rb::FileResult list(const std::string& folder, std::vector<std::string>& names) override;
    rb::FileResult list_kinds(const std::string& folder, std::vector<rb::Listed>& found) override;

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
    disk::Error names_in(const std::string& folder, std::vector<std::string>& names, std::vector<disk::Info>* infos = nullptr);
    bool open_reader(const std::string& path, rb::FileResult& problem);
    bool add(const std::string& path, std::optional<uint64_t> position, std::string_view data);
    bool open_writer(const std::string& path, std::optional<uint64_t> position);
    bool write_out();
    bool write_again(size_t size);
    void note(bool written);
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
    // Of writer_'s file: where the next block goes, where the first one went since it was opened, and its size before that. When
    // that size is more than the start, there are old bytes, and what is written over them can't be seen in the size.
    uint64_t written_ = 0, start_ = 0, before_ = 0;
    // A file that was appended to and not flushed since.
    struct Unsure {
        uint64_t from = 0, end = 0;  // where that began and ended
        uint64_t size = 0;           // what the file must have
        bool lost = false;  // some of it couldn't be written. Then flush and rename fail until append_at begins at `from` or before
    };
    std::map<std::string, Unsure> unsure_;  // by name_key
    std::map<std::string, Unsure>::node_type node_;  // writer_'s for unsure_, made while there is memory: noting must not fail
};
