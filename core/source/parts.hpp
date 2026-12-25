// Many small records in a few large files, for what the app keeps from a server: its covers, and its games' details.
//
// A folder for each server, named by a hash of its address. There a shelf's records, such as a console's covers, are in parts,
// "<shelf>-<number><ending>", which are only ever added to until one is full, and then goes on in the next one. So a power loss
// can only spoil the end of a part: nothing is added after that, and all before it stays good. Of two records with one name the
// later one counts. A part whose records were nearly all replaced by newer ones is deleted.
//
// All numbers in the files are little-endian, and everything begins at a multiple of 512 bytes. A part starts with a sector that
// has its version and its row, see save. Then each record has a head with its key, its length and two checksums. A full part ends
// with a list of its records, so that a shelf with thousands of them opens quickly. No name has the address in it.
//
// Nothing here is special to one console. The format can't change: the players' covers are in it.
#pragma once
#include "rb/files.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Not for several threads at once: who uses it has a lock. A call waits for the drive.
class Parts {
public:
    static constexpr size_t sectorBytes = 512;
    static constexpr uint64_t pauseSeconds = 10;  // after a failure the drive isn't asked for this long

    struct Format {
        const char* magic;        // four letters, which every head begins with
        std::string_view ending;  // of the files, in small letters
        uint32_t version;         // parts with a lower one are deleted, see remove_old, and those with a higher one left alone
        uint64_t partBytes;       // the most of a part: a power of 2, at most 32 MB
        uint32_t mostRecords;     // in a part. Its list takes 10 bytes for each
        uint32_t longest;         // of a record
    };
    struct Key {
        uint64_t name = 0;     // in one shelf the lower 32 bits have to be enough to tell two records apart
        uint32_t version = 0;  // another one is another record that takes the old one's place. Not `damaged`
        uint32_t index() const { return static_cast<uint32_t>(name); }
        bool operator==(const Key&) const = default;
    };
    static constexpr uint32_t damaged = 0;  // no record has this version

    // Unread: call read_on first. Away: the drive can't be read now.
    enum class Known { Unread, Missing, Here, Away };
    // None: an empty record was saved. Else ask look again.
    enum class Read { Ok, None, Failed };
    // TooLong: only this record can't be saved. Failed: the drive can't be written now, or the shelf is Unread, also because another
    // program has changed its files: then call read_on, and this again.
    enum class Saved { Ok, NoRoom, TooLong, Failed };

    // folder: such as data/covers. It is made with the first record. The format's texts have to stay.
    Parts(Files&, std::string folder, std::function<uint64_t()> seconds, Format);

    // origin: of the server, as origin_of gives it. name: the shelf's, the same for all of its records.
    // Reads the next part of what is saved. False when there is nothing left to read, or the drive is away.
    bool read_on(const std::string& origin, const std::string& name);
    // How many records of the shelf are saved, as far as it was read.
    size_t saved(const std::string& origin, const std::string& name);
    // Uses no files.
    Known look(const std::string& origin, const std::string& name, const Key&);
    Read read(const std::string& origin, const std::string& name, const Key&, std::string& data);
    // It was read, but it is of no use: it is Missing from now on, and the next one that is saved takes its place.
    void spoiled(const std::string& origin, const std::string& name, const Key&);
    // row: 0 or 1. Records of different rows are never in one part.
    Saved save(const std::string& origin, const std::string& name, const Key&, std::string_view data, int row);

    // What the records of the shelves that were read take, without the empty ones.
    struct Taken {
        uint64_t bytes = 0, records = 0;
    };
    Taken taken() const;

    // Looks at one part of any server, and deletes it when it is from an older version of the app or damaged at its start. False
    // when there is nothing left to do until the next start of the app, or the drive is away. Nothing of such a part is ever given.
    // One that can't be read is left alone until the next start.
    bool remove_old();
    // What all servers' parts take, as last counted and with the changes since.
    uint64_t used() const { return used_; }
    // Looks it up. False when that failed.
    bool count();
    // False when something is left. Other files stay. goesOn: asked before each file. After false it ends with those that are
    // deleted.
    bool remove_server(const std::string& origin, const std::function<bool()>& goesOn);
    bool remove_all(const std::function<bool()>& goesOn);

    size_t index_bytes() const;  // the memory for what is known about the records

private:
    struct Entry {
        uint32_t name = 0, version = 0;  // of Key. Version `damaged`: it can't be read, and the next one has to be in a later place
        uint32_t place = 0;              // the part's number, and in the last bits its sector
    };
    struct Part {
        uint32_t number = 0;
        uint64_t size = 0;
        uint32_t records = 0;  // also those that were replaced since
        uint32_t empty = 0;    // so many of them
        std::optional<int> open = {};  // its row, when more can be added
    };
    struct Shelf {
        std::string start;  // of the parts' paths
        std::vector<Entry> records = {};  // once it is known: sorted by name, and each name once
        std::vector<Part> parts = {};     // by number
        size_t next = 0;            // the part to read next
        bool listed = false, known = false;
    };
    struct Head {
        uint8_t kind = 0;
        Key key = {};
        uint32_t length = 0, sum = 0;
    };

    std::string head_of(const Head&) const;
    std::optional<Head> read_head(const char* sector) const;
    static uint32_t sectors(const Head&);
    std::string path_of(const Shelf& shelf, uint32_t number) const { return shelf.start + std::to_string(number) + std::string(format_.ending); }
    uint32_t part_at(const Entry& entry) const { return entry.place >> sectorBits_; }
    uint32_t sector_at(const Entry& entry) const { return entry.place & ((1u << sectorBits_) - 1); }

    std::string server_folder(const std::string& origin) const;
    Shelf& shelf_of(const std::string& origin, const std::string& name);
    bool away() const { return seconds_() < awayUntil_; }
    bool failed();
    bool drive_answers();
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
    uint32_t live(const Shelf&, uint32_t number) const;
    void forget_part(Shelf&, uint32_t number);
    bool add(Shelf&, Part&, const std::string& data);
    void close_part(Shelf&, Part&);
    void remove_worn(Shelf&, uint32_t number);
    bool server_folders(std::vector<std::string>& folders);
    bool files_below(const std::string& folder, std::vector<std::string>& paths);
    bool remove_folder(const std::string& folder, const std::function<bool()>& goesOn);

    Files& files_;
    const std::string folder_;
    const std::function<uint64_t()> seconds_;
    const Format format_;
    const uint32_t sectorBits_;  // of Entry::place: a part has 2^sectorBits_ sectors
    const size_t listSectors_;   // the most that a part's list takes
    std::string origin_;                    // whose records shelves_ has
    std::map<std::string, Shelf> shelves_;  // by their names in the files
    uint64_t awayUntil_ = 0, fullUntil_ = 0;  // seconds: when reading and when writing is tried again
    uint64_t used_ = 0;
    std::optional<std::vector<std::string>> toLookAt_;  // for remove_old: the parts, once they were listed
};

}  // namespace rb
