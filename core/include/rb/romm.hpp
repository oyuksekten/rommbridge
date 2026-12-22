#pragma once
#include "rb/account.hpp"
#include "rb/http.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Shown in RomM's device list. Keep it equal to APP_VER in ps3/sfo.xml.
inline constexpr char appVersion[] = "0.1";

// All text is valid UTF-8 without control characters.
struct Platform {
    int id;
    std::string slug, name;
    int romCount;
};
struct RomFile {
    int id;
    std::string name;  // without its folder, so two files of one game can have the same name
    uint64_t size;
    std::string updatedAt, sha1, md5;  // hashes in lower case, empty when RomM has none
    bool missing;
};
struct Rom {
    int id;
    std::string name, platformSlug, cover;  // cover: as RomM sends it, for Romm::cover; empty without one
    std::vector<RomFile> files;
};
struct RomPage {
    std::vector<Rom> items;
    int total;
};

// SignedOut also covers a missing permission: the player can allow fewer than the two that are asked for.
enum class Api { Ok, Offline, BadCertificate, SignedOut, TooOld, Busy, BadReply };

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
    Api roms(int platformId, std::string_view search, int offset, int limit, RomPage&);
    // The picture file as it is, at most 1 MB. RomM names it .png, but it can also be a WebP.
    Api cover(const Rom&, std::string& png);
    // Revokes the token on the server and forgets it here. Ok also when the server had revoked it before.
    // Anything else means the server could not be told. Call delete_account next, in every case.
    Api disconnect();
    std::string file_url(const Rom&, const RomFile&) const;

private:
    Api send(Request, Reply&);

    Http& http_;
    Account account_;
};

}  // namespace rb
