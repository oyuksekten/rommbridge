#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Failed: something may be there, but it could not be read.
enum class FileResult { Ok, Missing, Failed };
// Other: a link, or it isn't known what it is.
enum class FileKind { File, Folder, Other };
struct Listed {
    std::string name;
    FileKind kind;
#ifdef RB_PSP
    uint64_t bytes = 0;  // of a file
#endif
};

// Paths are absolute. When the memory is short a call may throw std::bad_alloc; otherwise nothing throws. Calls that create a file also create its missing folders.
// A write_atomic, truncate, rename or remove that returned true survives a power loss.
class Files {
public:
    virtual ~Files() = default;

    // For files and folders. False only when there is certainly nothing.
    virtual bool exists(const std::string& path) = 0;
    // Failed for a folder, and when the drive isn't there.
    virtual FileResult size(const std::string& path, uint64_t& bytes) = 0;
    // Ok with got < length means the file ends there; from the end on, got is 0.
    virtual FileResult read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) = 0;
    // Creates or replaces a small file. Even after a failure or a power loss it holds the old or the new content.
    virtual bool write_atomic(const std::string& path, std::string_view content) = 0;
    // Creates the file if needed. After false, any part of the data may have been added.
    virtual bool append(const std::string& path, std::string_view data) = 0;
    // True once everything appended so far is on the disk. Until then a power loss may take it back,
    // and with it the whole file if that is new.
    virtual bool flush(const std::string& path) = 0;
    // Before another program may use the files: forgets what was appended and not flushed, and holds no file open. Then no
    // later call writes any of it. How much of it is in the file already isn't known. Never throws.
    virtual void drop() = 0;
    // A download that was interrupted can have more bytes in its file than are recorded. With canShorten (console.hpp) they are
    // cut off with truncate. Without it append_at writes over them, and until then the size says nothing about what has arrived.
    //
    // Only shortens: false when the file is smaller than `bytes`.
    virtual bool truncate(const std::string&, uint64_t) { return false; }
    // append, but to this position. It is the one where the last call ended, or an earlier one that all up to it was flushed:
    // that forgets data that was lost since. False when the file ends before it, and after a loss that isn't forgotten.
    // flush means the same as after append.
    virtual bool append_at(const std::string&, uint64_t, std::string_view) { return false; }
    // All or nothing, within one drive. Never replaces: false when something is at `to`. Doesn't flush, so a power
    // loss can still cut or take an unflushed file under its new name.
    virtual bool rename(const std::string& from, const std::string& to) = 0;
    // For files. True when nothing is left there, also when nothing was.
    virtual bool remove(const std::string& path) = 0;
    // Only for an empty folder. True when nothing is there afterwards.
    virtual bool remove_folder(const std::string& path) = 0;
    // Free space on the drive that holds the path, which need not exist yet.
    virtual FileResult free_bytes(const std::string& path, uint64_t& bytes) = 0;
    // Names of the files and folders directly inside a folder, in any order.
    virtual FileResult list(const std::string& folder, std::vector<std::string>& names) = 0;
    // The same with what each of them is itself, without following a link. Failed also where that can't be known.
    virtual FileResult list_kinds(const std::string&, std::vector<Listed>& found) {
        found.clear();
        return FileResult::Failed;
    }
};

}  // namespace rb
