// The covers that are saved on the memory stick, so that one that was seen once needs no request any more.
//
// data/covers has a folder for each server, and there each console has its covers in parts, see parts.hpp, which end with ".covers".
// A record is a cover: a JPEG file, or nothing when it is known that there is no picture. Its key is a hash of the cover's path. The
// two rows keep those that were seen while browsing apart from those that came with "Download all covers".
// This version of the parts is the second: in the first the covers weren't compressed, so those are deleted, see remove_old. No file has
// an address, a name or a token in it.
//
// Nothing here is special to the PSP, but only the PSP uses it.
#pragma once
#ifdef RB_PSP
#include "lock.hpp"
#include "parts.hpp"

#include <cstdint>
#include <functional>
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
    static constexpr uint64_t pauseSeconds = Parts::pauseSeconds;

    using Known = Parts::Known;
    // None: it is known that there is no picture that can be shown. Else ask look again.
    using Read = Parts::Read;
    using Saved = Parts::Saved;
    enum class From { Browsing, All };

    // folder: such as data/covers. It is made with the first cover.
    SavedCovers(Files& files, std::string folder, std::function<uint64_t()> seconds)
        : parts_(files, std::move(folder), std::move(seconds), {"RBCV", ".covers", 2, partBytes, 200, longestPicture}) {}
    bool ready() const { return lock_.ready(); }

    // origin: of the server, as origin_of gives it.
    // Reads the next part of what is saved for the console. False when there is nothing left to read, or the stick is away.
    bool read_on(const std::string& origin, const std::string& console);
    // How many covers of the console are saved, as far as it was read.
    size_t saved(const std::string& origin, const std::string& console);
    // Uses no files.
    Known look(const std::string& origin, const CoverName&);
    Known last_known(const std::string& origin, const CoverName&);  // see Parts
    Read read(const std::string& origin, const CoverName&, std::string& picture);
    // The same, and with one call for the drive also those of the others, of the same console, that lie near it. more: one for each of them.
    Read read_near(const std::string& origin, const CoverName&, std::string& picture, const std::vector<std::string>& others,
                   std::vector<std::optional<std::string>>& more);
    // It was read, but it can't be shown: it is Missing from now on, and the next one that is saved takes its place.
    void spoiled(const std::string& origin, const CoverName&);
    // An empty picture says that there is none. Failed too while the console is Unread, see Parts::Saved.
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
    static Parts::Key key_of(const std::string& path);
    static bool always() { return true; }

    Lock lock_;
    Parts parts_;
};

}  // namespace rb
#endif
