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

#include <algorithm>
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
        // How much is read at once while a part without a list is looked through: a sector when its records are large, so that they
        // are skipped, and much more when they are small.
        size_t readBytes = sectorBytes;
        // What is left in a part that is nearly all old is saved once more before that part is deleted. Else it is lost with it.
        bool movesLast = false;
        // A damaged part stays until mend is called. Else one without its start is deleted as soon as it is found.
        bool mends = false;
        // Whether another file in a server's folder, by its name in small letters, is of the same owner: then it is counted and
        // deleted with the parts.
        bool (*others)(std::string_view name) = nullptr;
    };
    struct Key {
        uint64_t name = 0;     // in one shelf the lower 32 bits have to be enough to tell two records apart
        uint32_t version = 0;  // another one is another record that takes the old one's place. Not `damaged`
        uint32_t index() const { return static_cast<uint32_t>(name); }
        bool operator==(const Key&) const = default;
    };
    static constexpr uint32_t damaged = 0;  // no record has this version

    // Unread: call read_on first. Here can be said before the whole shelf was read, and then it can be read already. Away:
    // the drive can't be read now.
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
    // The same, but never Away: what was known before the drive was.
    Known last_known(const std::string& origin, const std::string& name, const Key&);
    Read read(const std::string& origin, const std::string& name, const Key&, std::string& data);
    // The same, and with that one read also what lies near it of these: as many of them as 64 KB can have. more: one for each of them,
    // without a value for those that weren't read or have no data.
    Read read_near(const std::string& origin, const std::string& name, const Key&, std::string& data, const std::vector<Key>& others,
                   std::vector<std::optional<std::string>>& more);
    // It was read, but it is of no use: it is Missing from now on, and the next one that is saved takes its place.
    void spoiled(const std::string& origin, const std::string& name, const Key&);
    // row: 0 or 1. Records of different rows are never in one part.
    Saved save(const std::string& origin, const std::string& name, const Key&, std::string_view data, int row);

    struct Record {
        Key key;
        std::string data;
    };
    // The same for many, with as few writes as there can be. The names differ. They are saved in this order, so that after a power
    // loss, or after Failed, the first ones are there. TooLong: one of them is, and none was saved.
    Saved save_all(const std::string& origin, const std::string& name, const std::vector<Record>&, int row);
    // The version of the record that is saved with this name, `damaged` when there is none. Uses no files.
    uint32_t version_of(const std::string& origin, const std::string& name, uint32_t record);
    // Reads those that are saved, in whichever version, with as few reads as there can be. In the same order.
    std::vector<std::optional<std::string>> read_all(const std::string& origin, const std::string& name, const std::vector<uint32_t>& records);
    // Whether some record may be missing while an older one of the same name is still here, because a part is damaged. Not for the
    // end of a part that a power loss has cut: what came later isn't there either.
    bool has_gaps(const std::string& origin, const std::string& name) { return shelf_of(origin, name).gaps; }
    // The same for parts that can't be read now, by number. They can be good, and then they are here again at another start.
    std::vector<uint32_t> unread(const std::string& origin, const std::string& name);
    // Whether a part is damaged, also at its end.
    bool is_broken(const std::string& origin, const std::string& name);
    // Saves what is good in such parts once more, deletes them, and then nothing is broken and there are no gaps. Of a record that can't
    // be read an empty one stays, so that no older one takes its place at the next start. False when a part has to stay for now.
    // Before this, note on the drive what the gaps mean: afterwards nobody can tell that there were some.
    bool mend(const std::string& origin, const std::string& name);
    // Only those that `keeps` wants stay known. The others go with their part once hardly anything is left of it.
    void keep_only(const std::string& origin, const std::string& name, const std::function<bool(uint32_t record)>& keeps);
    // The folder for a server's files. For the owner's other files, whose changes it tells with other_changed.
    std::string server_folder(const std::string& origin) const;
    void other_changed(uint64_t before, uint64_t now) { used_ = used_ - std::min(used_, before) + now; }
    bool away() const { return seconds_() < awayUntil_; }

    // What the records of the shelves that were read take, without the empty ones.
    struct Taken {
        uint64_t bytes = 0, records = 0;
    };
    Taken taken() const;

    // Looks at one part of any server, and deletes it when it is from an older version of the app or, without Format::mends, damaged at its start. False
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
#ifdef RB_PSP
    // Deletes all records of the shelf. False when something is left: then nothing of it is known until it is read again.
    bool remove_shelf(const std::string& origin, const std::string& name);
#endif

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
        bool broken = false;           // see is_broken
        bool unread = false;           // it can't be read since the start of the app
    };
    // A part without a list that was looked through up to here.
    struct Scan {
        uint64_t at = sectorBytes;
        int row = 0;
        bool good = true;
        bool skipped = false;       // something that wasn't a good head
        size_t recordsBefore = 0;   // of the shelf
        bool gapsBefore = false;
    };
    struct Shelf {
        std::string start;  // of the parts' paths
        std::vector<Entry> records = {};  // once it is known: sorted by name, and each name once
        std::vector<Part> parts = {};     // by number
        size_t next = 0;            // the part to read next
        bool listed = false, known = false;
        bool gaps = false;  // see has_gaps
        std::optional<Scan> scan = {};  // of the part to read next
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

    Shelf& shelf_of(const std::string& origin, const std::string& name);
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
    bool read_scanned(Shelf&, Part&);
    static void finish(Shelf&);
    static Entry* find(Shelf&, const Key&);
    static void make_room(Shelf&, size_t more);
    static void put(Shelf&, const Entry&);
    static Part* part_of(Shelf&, uint32_t number);
    uint32_t live(const Shelf&, uint32_t number) const;
    void forget_part(Shelf&, uint32_t number);
    bool add(Shelf&, Part&, const std::string& data);
    void close_part(Shelf&, Part&);
    Part* open_part(Shelf&, int row);
    Saved add_records(Shelf&, const std::vector<Record>&, int row);
    void remove_worn(Shelf&, uint32_t number, int row);
    bool move_last(Shelf&, uint32_t number, int row, bool unreadToo);
    bool server_folders(std::vector<std::string>& folders);
    bool files_below(const std::string& folder, std::vector<std::string>& paths, bool others);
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
