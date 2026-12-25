// The covers that are saved on the memory stick, so that one that was seen once needs no request any more.
//
// data/covers has a folder for each server, named by a hash of its address. There a console's covers are in parts,
// "<console>-<number>.covers", which are only ever added to until one is full, and then goes on in the next one. So a power loss
// can only spoil the end of a part: nothing is added after that, and all before it stays good. A part whose covers were nearly
// all replaced by newer ones is deleted.
//
// All numbers in the files are little-endian, and everything begins at a multiple of 512 bytes. A part starts with a sector
// that has its version and whether its covers were seen while browsing or came with "Download all". Then each cover has a head
// with hashes of its name, its length and two checksums. A full part ends with a list of its covers, so that a console with
// thousands of them opens quickly. A cover is a JPEG file, and this version of the parts is the second: in the first the covers
// weren't compressed, so those parts are deleted, see remove_old. No file has an address, a name or a token in it.
//
// Nothing here is special to the PSP, but only the PSP uses it.
#pragma once
#ifdef RB_PSP
#include "lock.hpp"
#include "rb/files.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rb {

struct CoverName {
    std::string console;  // a name for it, the same for all of its covers
    std::string path;     // Rom::cover, with its "?ts=" that changes with the picture
};
// RomM's path has the console's number: "/assets/romm/resources/roms/<console>/<game>/cover/...". Without it: "other".
CoverName cover_name(std::string path);

// For any number of threads. A call waits for the stick, and for other calls, so never call it with App's lock held or on the
// main thread.
class SavedCovers {
public:
    static constexpr uint64_t partBytes = 4 << 20;
    static constexpr uint32_t longestPicture = 64 << 10;  // more than a PSP's cover can take, even of noise in all colours
    // What a cover takes, with its head, before enough are saved to tell. 200 made-up ones took 11.8 KB on average, and those with
    // much writing 13.3 KB.
    static constexpr uint64_t coverBytes = 28 * 512;
    static constexpr uint64_t pauseSeconds = 10;    // after a failure the stick isn't asked for this long

    // Unread: call read_on first. Away: the stick can't be read now.
    enum class Known { Unread, Missing, Here, Away };
    // None: it is known that there is no picture that can be shown. Else ask look again.
    enum class Read { Ok, None, Failed };
    // TooLong: only this picture can't be saved. Failed: the stick can't be written now.
    enum class Saved { Ok, NoRoom, TooLong, Failed };
    enum class From { Browsing, All };

    // folder: such as data/covers. It is made with the first cover.
    SavedCovers(Files& files, std::string folder, std::function<uint64_t()> seconds)
        : files_(files), folder_(std::move(folder)), seconds_(std::move(seconds)) {}
    bool ready() const { return lock_.ready(); }

    // origin: of the server, as origin_of gives it.
    // Reads the next part of what is saved for the console. False when there is nothing left to read, or the stick is away.
    bool read_on(const std::string& origin, const std::string& console);
    // How many covers of the console are saved, as far as it was read.
    size_t saved(const std::string& origin, const std::string& console);
    // Uses no files.
    Known look(const std::string& origin, const CoverName&);
    Read read(const std::string& origin, const CoverName&, std::string& picture);
    // It was read, but it can't be shown: it is Missing from now on, and the next one that is saved takes its place.
    void spoiled(const std::string& origin, const CoverName&);
    // An empty picture says that there is none. Failed too while the console is Unread, also when that is because another program has
    // changed its files: call read_on, and then this again.
    Saved save(const std::string& origin, const CoverName&, const std::string& picture, From);

    // About what the next cover will take, rather too much: from the pictures that are saved, as far as their consoles were read. Never 0.
    uint64_t usual_bytes();

    // Looks at one part of any server, and deletes it when it is from an older version of the app or damaged at its start. False
    // when there is nothing left to do until the next start of the app, or the stick is away. Nothing shows a cover of such a part.
    // One that can't be read is left alone until the next start.
    bool remove_old();
    // What all servers' covers take, as last counted and with the changes since.
    uint64_t used();
    // Looks it up. False when that failed.
    bool count();
    // False when something is left. Other files stay. goesOn: asked before each file. After false it ends with those that are
    // deleted.
    bool remove_server(const std::string& origin, const std::function<bool()>& goesOn = always);
    bool remove_all(const std::function<bool()>& goesOn = always);

    size_t index_bytes();  // the memory for what is known about the covers

private:
    // From the hash of the path without its "?ts=", and of that.
    struct Key {
        uint64_t name = 0;
        uint32_t version = 0;
        uint32_t index() const { return static_cast<uint32_t>(name); }
        bool operator==(const Key&) const = default;
    };
    struct Entry {
        uint32_t name = 0, version = 0;  // of Key. Version `damaged`: it can't be read, and the next one has to be in a later place
        uint32_t place = 0;              // the part's number, and in the last 13 bits its sector
    };
    struct Part {
        uint32_t number = 0;
        uint64_t size = 0;
        uint32_t covers = 0;  // also those that were replaced since
        uint32_t none = 0;    // so many of them say that there is no picture
        std::optional<From> open = {};  // more can be added
    };
    // What is known of one console.
    struct Shelf {
        std::string start;  // of the parts' paths
        std::vector<Entry> covers = {};  // once it is known: sorted by name, and each name once
        std::vector<Part> parts = {};    // by number
        size_t next = 0;            // the part to read next
        bool listed = false, known = false;
    };
    struct Record {
        uint8_t kind = 0;
        Key key = {};
        uint32_t length = 0, sum = 0;
    };

    static Key key_of(const std::string& path);
    static std::string head_of(const Record&);
    static std::optional<Record> read_head(const char* sector);
    static uint32_t sectors(const Record&);
    static std::string path_of(const Shelf& shelf, uint32_t number) { return shelf.start + std::to_string(number) + ending; }

    std::string server_folder(const std::string& origin) const;
    Shelf& shelf_of(const std::string& origin, const std::string& console);
    bool away() const { return seconds_() < awayUntil_; }
    bool failed();
    bool stick_answers();
    template <typename Call>
    FileResult twice(const Call&);
    FileResult size_of(const std::string& path, uint64_t& bytes);
    FileResult read_file(const std::string& path, uint64_t at, char* buffer, size_t length, size_t& got);
    bool list_all(std::vector<std::string>& paths);
    bool read_next(Shelf&);
    bool list_parts(Shelf&);
    bool read_part(Shelf&, Part&);
    bool skip_part(Shelf&);
    bool read_list(Shelf&, Part&);
    bool scan(Shelf&, Part&);
    static void finish(Shelf&);
    static Entry* find(Shelf&, const Key&);
    static void make_room(Shelf&, size_t more);
    static void put(Shelf&, const Entry&);
    static Part* part_of(Shelf&, uint32_t number);
    static uint32_t live(const Shelf&, uint32_t number);
    void forget_part(Shelf&, uint32_t number);
    bool add(Shelf&, Part&, const std::string& data);
    void close_part(Shelf&, Part&);
    void remove_worn(Shelf&, uint32_t number);
    bool server_folders(std::vector<std::string>& folders);
    bool files_below(const std::string& folder, std::vector<std::string>& paths);
    bool remove_folder(const std::string& folder, const std::function<bool()>& goesOn);
    static bool always() { return true; }

    static constexpr char ending[] = ".covers";
    static constexpr uint32_t damaged = 0;  // no cover has this version

    Files& files_;
    const std::string folder_;
    const std::function<uint64_t()> seconds_;
    Lock lock_;
    std::string origin_;                   // whose covers shelves_ has
    std::map<std::string, Shelf> shelves_;  // by the console's name in the files
    uint64_t awayUntil_ = 0, fullUntil_ = 0;  // seconds: when reading and when writing is tried again
    uint64_t used_ = 0;
    std::optional<std::vector<std::string>> toLookAt_;  // for remove_old: the parts, once they were listed
};

}  // namespace rb
#endif
