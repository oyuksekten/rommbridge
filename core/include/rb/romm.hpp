#pragma once
#include "rb/account.hpp"
#include "rb/http.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// <major>.<minor>, shown in RomM's device list. APP_VER in ps3/sfo.xml is the same version with two digits for each
// part, so 0.1 is 00.01 there. Change both together.
inline constexpr char appVersion[] = "0.1";

// All text is valid UTF-8 without control characters, but otherwise as the server sent it.
struct Platform {
    int id;
    std::string slug, name;
    int romCount;
    std::string folder = {};  // its name in the library, which can differ from slug. Can be empty
};
// A BIOS file, as RomM keeps them for each platform.
struct Firmware {
    int id = 0, platform = 0;
    std::string name = {};
    uint64_t size = 0;
    std::string sha1 = {}, md5 = {};  // as in RomFile
    bool missing = false;
};
// Never use a name or folder from the server as a path on the disk before cleaning them: both can hold "/" and "..".
struct RomFile {
    int id;
    std::string name;      // without its folder, so two files of one game can have the same name
    // Inside the game, such as "dlc" or "discs/1". Empty only for a file certainly at its top level. When the game's own
    // folder isn't known, the whole path in the library; "?" when RomM gave none.
    std::string folder;
    std::string category;  // RomM's word, such as "game", "dlc", "update" or "manual". Can be empty
    uint64_t size;
    std::string updatedAt, sha1, md5;  // hashes in lower case, empty when RomM has none
    bool missing;
    // The player doesn't want it: it is still a file of the game, but place() leaves it out.
    bool leftOut = false;
    std::string discId = {};  // of an EBOOT.PBP, such as "ABCD12345". Empty until it is known
};
struct Rom {
    int id;
    std::string name, platformSlug, cover;  // cover: as RomM sends it, for Romm::cover; empty without one
    std::vector<RomFile> files;
    std::string console = {};  // the name of its platform, as in Platform::name. Can be empty
    std::string fsName = {};   // the game's file or folder name on the server
    std::string consoleFolder = {};  // of its platform, as in Platform::folder. Can be empty
    std::string updatedAt = {};      // by the server's clock, as RomM sends it. Can be empty
    std::string titleId = {};        // the console's own id for the game, such as BLUS-00001, as RomM read it from the file. Can be empty
};
// Where the games with this first letter begin.
struct Letter {
    char name;  // 'A' to 'Z', or '#' for everything before them, from Z to A after them
    int first;  // a place in the whole list, from 0
    bool operator==(const Letter&) const = default;
};
// Name A-Z, name Z-A, newest added, largest, newest released and best rated first.
enum class Sort { NameUp, NameDown, Added, Largest, Released, Rated };
inline constexpr Sort allSorts[] = {Sort::NameUp, Sort::NameDown, Sort::Added, Sort::Largest, Sort::Released, Sort::Rated};
// Only games that have all of these. What is empty or false doesn't matter.
struct RomFilter {
    std::string genre = {}, players = {}, region = {};  // as in RomValues
    bool favourites = false;                            // of the player, on the server
    bool any() const { return *this != RomFilter(); }
    bool operator==(const RomFilter&) const = default;
};
// What the games of a console have, each once and in the server's order.
struct RomValues {
    std::vector<std::string> genres = {}, players = {}, regions = {};  // players: such as "1-4"
    bool operator==(const RomValues&) const = default;
};
// A collection of the player, or a public one of somebody else.
struct CollectionId {
    int id = 0;
    bool smart = false;  // RomM chooses its games by a filter, and numbers these by themselves
    bool operator==(const CollectionId&) const = default;
};
struct Collection {
    CollectionId id = {};
    std::string name = {};
    int games = 0;            // of all consoles
    bool favourites = false;  // what RomFilter::favourites finds
#ifdef RB_PSP
    std::string made = {};    // when, as RomM sends it. Another one with the same number was made at another time
    bool operator==(const Collection&) const = default;
#endif
};
#ifdef RB_PSP
// What is kept of the server's list.
inline constexpr size_t mostCollections = 1000, longestCollectionName = 100, longestMade = 40;
#endif
struct RomQuery {
    std::vector<int> platformIds = {};  // empty: all consoles
    std::string search = {};
    Sort sort = Sort::NameUp;
    bool letters = false;  // ask for them too. RomM has them only for the two sorts by name
    bool files = true;     // false: Rom::files stays empty, and the answer is much shorter
    RomFilter filter = {};
    std::optional<CollectionId> collection = {};  // only its games
};
struct RomPage {
    std::vector<Rom> items;
    int total;
    std::vector<Letter> letters = {};  // in the order of the list
};
// All games of a console in one of the orders.
struct RomOrder {
    std::vector<int> ids;  // of the games, each once
    std::vector<Letter> letters = {};
    bool operator==(const RomOrder&) const = default;
};

// SignedOut also covers a missing permission: the player can allow fewer than are asked for.
// NoMemory: the PS3 ran out of it, which says nothing about the server.
enum class Api { Ok, Offline, BadCertificate, SignedOut, TooOld, Busy, BadReply, NoMemory };

struct PairCode {
    std::string deviceCode;  // secret: never show or log it
    std::string userCode, page, pageWithCode;
    int interval, expiresIn;  // seconds
};
// Waiting:  ask again after the interval.
// SlowDown: the caller adds 5 seconds to its interval, for this and all later calls.
// Offline:  no usable answer, such as no network or a 502. Pairing goes on: ask again after the interval.
// The caller stops after expiresIn seconds. Denied and Expired need a new pair_start.
enum class PairState { Waiting, SlowDown, Approved, Denied, Expired, Offline };

// Talks only to the account's origin. Results are empty unless the answer is Ok. Use one per thread, like Http.
// In the whole app, only one thread at a time may call a method that handles JSON: on PS3 json-c changes the process's
// number format (LC_NUMERIC) while it reads. Only cover, icon, start_of, disconnect and file_url don't handle JSON.
// On a PSP any thread may: there one waits while another reads.
#ifdef RB_PSP
// What RomM knows of a game, for the player to read: plain UTF-8 of a bounded length, see about.hpp. Empty for what it doesn't know.
struct RomAbout {
    std::string year = {}, genres = {}, players = {}, companies = {};
    std::string text = {};  // in lines
    bool any() const { return !(year.empty() && genres.empty() && players.empty() && companies.empty() && text.empty()); }
    bool operator==(const RomAbout&) const = default;
};
#endif

class Romm {
public:
    // To pair, the account needs only its origin and installId (see install_id).
    Romm(Http&, Account);

    // Ok from 5.5.2 on. A pre-release such as 5.5.2-beta.1 comes before 5.5.2, so it is TooOld.
    Api version(std::string& found);
    Api pair_start(PairCode&);
    // On Approved, save `account` and use it for a new Romm: this one stays signed out.
    PairState pair_poll(const PairCode&, Account& account);

    Api platforms(std::vector<Platform>&);
    // Up to 1000 at a time. BadReply can also mean the page is over 16 MB, which takes many thousands of files:
    // ask for fewer games.
    // The letters stay empty when RomM gives none, or none that make sense: that is still Ok.
    Api roms(const RomQuery&, int offset, int limit, RomPage&);
    // One game with fresh details. BadReply also when it is no longer on the server; gone says whether it is that.
    Api rom(int id, Rom&, bool* gone = nullptr);
    // For a copy of the lists, all without a search:
    static constexpr size_t mostIds = 1000000;
    // The order of all games of the console, in one short answer. Nothing when this RomM doesn't give it. It is whole: a reply that
    // has another number of games than it says, or one of them twice, is a BadReply.
    Api order(int platform, Sort, std::optional<RomOrder>&);
    // The same for a search or a filter. The letters come by themselves with a sort by name.
    Api order(const RomQuery&, std::optional<RomOrder>&);
    // What a filter can be for this console. BadReply also when this RomM doesn't say it.
    Api values(int platform, RomValues&);
    // When a game of the console was last changed, as Rom::updatedAt. Empty for a console without games.
    Api newest_change(int platform, std::string& time);
    // Those that were changed after a second before this time, the last changed one last, with their files. since: an updatedAt.
    // The second is for what was still being written then. An empty since: all games. Games with the same time come by their ids.
    // offset is only good for a list that hasn't changed: see changes.hpp.
    Api changed(int platform, const std::string& since, int offset, int limit, RomPage&);
    // The ids of all those, in the same order and in one short answer. BadReply also when this RomM doesn't give it.
    Api changed_ids(int platform, const std::string& since, std::vector<int>& ids);
    // A time as in Rom::updatedAt without its fraction, and a second earlier. Empty when it is something else.
    static std::string second_before(std::string_view time);
    // These, with their files and in no certain order. Those that are no longer on the server are left out.
    Api games(const std::vector<int>& ids, std::vector<Rom>&);
#ifdef RB_PSP
    // What it knows of a game. Gone: the server has no such game any more.
    Api about(const Rom&, RomAbout&, bool& gone);
#endif
    // The picture file as it is, at most 1 MB. A PNG when RomM made it, but not surely.
    Api cover(const Rom&, std::string& png);
    // The console's picture as a PNG, at most 1 MB. Asked for without the token.
    // BadReply: there is none, don't ask again. Offline, BadCertificate, Busy and NoMemory: it isn't known yet.
    Api icon(const Platform&, std::string& png);
    // The first bytes of a file, all of a smaller one. For the PARAM.SFO of an EBOOT.PBP. Ends as Offline once stop is set.
    Api start_of(const Rom&, const RomFile&, size_t bytes, std::string& data, const std::atomic<bool>* stop = nullptr);
    // SignedOut also when the player didn't allow them at pairing. notAllowed says whether it is that.
    // cut: there are more than mostCollections, only on a PSP.
    Api collections(std::vector<Collection>&, bool* notAllowed = nullptr, bool* cut = nullptr);
    // The BIOS files of all platforms. SignedOut also when the player didn't allow them at pairing.
    Api firmware(std::vector<Firmware>&);
    // A whole one, checked by its size and its hash. BadReply also for one over mostFirmware bytes.
    static constexpr uint64_t mostFirmware = 16u << 20;
    Api firmware_file(const Firmware&, std::string& data, const std::atomic<bool>* stop = nullptr);
    // Revokes the token on the server and forgets it here. Ok also when the server had revoked it before.
    // Anything else means the server could not be told. The token is gone after the first call, so a second one doesn't
    // ask again and returns the same. Call delete_account next, in every case.
    Api disconnect();
    std::string file_url(const Rom&, const RomFile&) const;

    // Whether the last answer was Offline because no server has the address's name. False when that isn't sure.
    bool name_missing() const { return nameMissing_; }

private:
    Api send(Request, Reply&);
    Api read_page(const std::string& query, RomPage&);
    Api read_order(const std::string& query, bool letters, bool down, std::optional<RomOrder>&);

    Http& http_;
    Account account_;
    bool nameMissing_ = false;
    Api disconnected_ = Api::Ok;  // what the first disconnect returned
};

}  // namespace rb
