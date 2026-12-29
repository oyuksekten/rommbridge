// A copy of the server's lists on the drive: its consoles, the order of their games, and the games with their files. So a list that was
// seen once shows at once, also without the server. It is only for showing: before a download the server is asked again.
//
// data/lists has a folder for each server, named by a hash of its address. In it are:
//   consoles                 the consoles, in the server's order
//   <console>-<sort>.order   the ids of all games of a console in that order, and its letters
//   <console>-<n>.games      the games, in parts, see parts.hpp. A record's name is the game's id, and its version a sum of its content
//   icons-<n>.games          the consoles' pictures
//   collections              on a PSP, RomM's collections. The files of one have "c<number>" for <console>, or "s<number>" for a smart one
//   about-<n>.games          on a PSP, what RomM knows of the games whose pages were opened, see about.hpp
// The first two are written whole, or not at all. A file that is damaged, or that another version of the app has written, is as if it
// weren't there. All numbers are little-endian. No file has an address or a token in it.
//
// Nothing here is special to one console.
#pragma once
#include "lock.hpp"
#include "parts.hpp"
#include "rb/romm.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rb {

// Whose games a list has: a console's, by Platform::id, or on a PSP a collection's. They never share a file.
struct ListOf {
    ListOf(int console) : name(std::to_string(console)) {}
#ifdef RB_PSP
    ListOf(CollectionId collection, std::string when) : name((collection.smart ? "s" : "c") + std::to_string(collection.id)), made(std::move(when)) {}
    ListOf(const Collection& collection) : ListOf(collection.id, collection.made) {}
#endif
    std::string name;  // in the files
#ifdef RB_PSP
    // As Collection::made. An order that was saved for another one with this number doesn't count.
    std::optional<std::string> made = {};
#endif
};

// For any number of threads. A call waits for the drive, and for other calls, so never call it with App's lock held or on the main
// thread. origin: of the server, as origin_of gives it.
class SavedLists {
public:
    using Result = Parts::Saved;
    // Of a game with many hundreds of files it is only noted that it is too long, and the server is always asked for it.
    static constexpr uint32_t longestRecord = 64 << 10;
    static constexpr uint64_t partBytes = 2 << 20;

    // folder: such as data/lists. It is made with the first file. longest: of a game's record.
    SavedLists(Files&, std::string folder, std::function<uint64_t()> seconds, uint32_t longest = longestRecord);
    bool ready() const { return lock_.ready(); }

    // False without a copy.
    bool consoles(const std::string& origin, std::vector<Platform>&);
    bool order(const std::string& origin, const ListOf&, Sort, RomOrder&);
    // These write nothing when the same is there already.
    Result save_consoles(const std::string& origin, const std::vector<Platform>&);
    Result save_order(const std::string& origin, const ListOf&, Sort, const RomOrder&);

    bool has_all_orders(const std::string& origin, const ListOf&);  // without a look into them

    // Reads the next part of what is known about the console's games. False when there is nothing left to read, or the drive is away.
    // Without it none of them is here.
    bool read_on(const std::string& origin, const ListOf&);
    bool known(const std::string& origin, const ListOf&);
    size_t count(const std::string& origin, const ListOf&);  // of the games. Uses no files, as the next two
    bool holds(const std::string& origin, const ListOf&, int game);  // also when it is too long
    // Up to when the copy has all changes of the games in it, as save_games was given it. Empty when that isn't known, also because a
    // damaged file can have hidden a newer record: then the server has to be asked for all games again, see changes.hpp.
    std::string since(const std::string& origin, const ListOf&);
    // One for each id. Nothing where the copy has none that can be used.
    std::vector<std::optional<Rom>> games(const std::string& origin, const ListOf&, const std::vector<int>& ids);
    // since: what holds once all of them are saved; empty when it stays as it is, as it also does before mend.
    // unread: games that the server can't give. An older record of them must not stay.
    Result save_games(const std::string& origin, const ListOf&, const std::vector<Rom>&, const std::string& since = {},
                      const std::vector<int>& unread = {});
    // To be called once all of the console was read, and before since. Replaces damaged files by what is good in them. When a newer
    // record can have been lost, `since` is forgotten before that, on the drive too, so that it doesn't count at the next start either.
    // That is also done, once, for a file that can't be read now. It stays, because it can be good. Without either it does nothing.
    Result mend(const std::string& origin, const ListOf&);
    // The server has only these. The others go from the drive with what is written later.
    void keep_only(const std::string& origin, const ListOf&, const std::vector<int>& ids);

    // name: Platform::slug and folder, so that another picture is another one. An empty picture: there is none.
    bool icon(const std::string& origin, const std::string& name, std::string& png);
    Result save_icon(const std::string& origin, const std::string& name, const std::string& png);

#ifdef RB_PSP
    // False when nothing of the game can be read now.
    bool about(const std::string& origin, const Rom& game, RomAbout&);
    // Nothing is written for a game of which nothing is known, unless something of it is kept.
    Result save_about(const std::string& origin, const Rom& game, const RomAbout&);

    // As for the consoles.
    bool collections(const std::string& origin, std::vector<Collection>&);
    Result save_collections(const std::string& origin, const std::vector<Collection>&);
    // Its order and its games. False when something is left.
    bool remove_collection(const std::string& origin, CollectionId);
    // The server has only these: what was kept of others goes, also of one that had the number of one of these. It is found by its files, so
    // nothing is forgotten when the list can't be read or when a file stayed. cut: it has more, so one that isn't there needn't be gone.
    // save: these are the saved list from now on. Without it the ones that are gone leave that list. False when something is left: then the
    // list stays as it was, or is gone when there are none now and none are to be saved.
    bool keep_collections(const std::string& origin, const std::vector<Collection>& now, bool cut, bool save);
#endif

    // As SavedCovers has them.
    bool remove_old();
    uint64_t used();
    bool count_used();
    bool remove_server(const std::string& origin, const std::function<bool()>& goesOn);
    bool remove_all(const std::function<bool()>& goesOn);
    size_t index_bytes();

private:
    std::optional<std::string> read_whole(const std::string& path, char kind);
    Result write_whole(const std::string& path, char kind, std::string content);
    bool gaps_are_known(const std::string& origin, const std::string& shelf);
    std::string unread_parts(const std::string& origin, const std::string& shelf);
    std::string order_path(const std::string& origin, const ListOf&, Sort) const;

    Lock lock_;
    Files& files_;
    const std::string folder_;
    const uint32_t longest_;
    Parts parts_;
};

}  // namespace rb
