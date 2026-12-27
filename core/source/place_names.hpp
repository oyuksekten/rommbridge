// What the tables of both consoles use: names of files and folders, and the choice of the game in a zip.
#pragma once
#include "rb/console.hpp"
#include "rb/places.hpp"
#include "text.hpp"

#include <map>
#include <set>

namespace rb {

inline constexpr size_t maxNameBytes = 200;
inline constexpr char unpackOnPc[] = "A .7z file has to be unpacked on a PC first";
inline constexpr char keepsNoNames[] = "This game's disc file names can't be kept on the " RB_DEVICE;
inline constexpr std::string_view discEndings = "iso cso zso jso dax";  // of a PSP's discs
inline constexpr char missingFile[] = "Missing on the server";

// The endings of the games that are in a zip of this console; empty when its zips aren't unpacked. Each console has its own.
std::string_view zip_endings(std::string_view slug);
// Whether a game's file can have this ending, in small letters. Each console has its own.
bool game_ending(std::string_view ending);

#ifdef RB_PSP
// Whether a game of a console that needs an emulator can have it on the memory stick, or its zip.
bool retro_ending(std::string_view ending);
#endif

// words has spaces between them.
bool has_word(std::string_view words, std::string_view word);
// Without the dot, in the name's own case; empty without one.
std::string_view ending_of(std::string_view name);
std::string_view stem_of(std::string_view name);
// Cuts so that the result with `tail` after it fits in a name, without splitting a UTF-8 letter.
std::string fit(std::string_view stem, const std::string& tail);
// A name that can only be a file in the folder it is put in, before it is cut to length.
std::string clean_name(std::string_view text);
// The name, cut to length, with " (number)" before its ending when number is over 1.
std::string numbered(const std::string& name, int number);
// The same for two names that are one file or folder on the games' drive. Only the case of A to Z is folded.
inline std::string name_key(std::string name) { return ignoresCase ? lower(name) : name; }
inline bool same_name(std::string_view a, std::string_view b) { return ignoresCase ? same_text(a, b) : a == b; }
// The folder chosen in Settings without slashes at its end. Empty unless it is a folder below root, such as "ms0:/".
std::string folder_below(std::string_view root, std::string_view chosen);

#ifndef RB_PSP
// Such as UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.
bool is_content_id(std::string_view text);
// The usual folders of the consoles that need an emulator, without those of a console for which another one is chosen.
std::vector<std::string> retro_folders(const Folders&);
// The consoles that have a game in one file with this ending, in small letters, in this usual folder; the likeliest first. Empty
// for all other folders.
std::vector<std::string> retro_consoles(std::string_view folder, std::string_view ending);
#endif
#ifdef RB_PSP
// Where a name says that it isn't a game's but SaveBridge's, this app's, or one of a file manager's folders of programs; npos
// when it doesn't. folder: also the custom firmware ARK's. The scan leaves such names out, and no game is saved in such a folder.
size_t program_in(std::string_view name, bool folder);
// The folders of a PSP's games, with the usual ones for those that aren't chosen or can't be used.
Folders with_usual_folders(const Folders& chosen);
// Where the games of a console go that has a folder of its own. folder: its name in the library. Give it with_usual_folders.
std::string console_folder(const std::string& slug, const std::string& folder, const Folders&);
#endif

// A category other than the game itself: DLC, a hack, a manual and so on.
inline bool extra(const RomFile& file) { return !file.category.empty() && file.category != "game"; }

// A file of a game while its place is looked for. Row: a row of the console's table.
template <typename Row>
struct CandidateOf {
    const RomFile* file;
    const Row* row;       // null when the type is refused
    std::string name;     // the name it is saved as
    std::string refusal;  // empty when it is accepted
    bool fixed = false;   // the name is not to be changed

    bool is(std::string_view ending) const { return lower(ending_of(name)) == ending; }
    bool unpacked() const { return row && is("zip") && !row->endings.empty(); }
};

// The names of some files. A zip that is unpacked also needs its name with every other ending.
class Names {
public:
    void add(const std::string& name, bool unpacked) {
        all_.insert(name_key(name));
        const std::string stem = name_key(std::string(stem_of(name)));
        stems_.insert(stem);
        if (unpacked) zips_.insert(stem);
    }
    bool have(const std::string& name, bool unpacked) const {
        const std::string stem = name_key(std::string(stem_of(name)));
        return all_.contains(name_key(name)) || zips_.contains(stem) || (unpacked && stems_.contains(stem));
    }

private:
    std::set<std::string> all_, stems_, zips_;
};

// Gives each accepted file a name that no other accepted file has. Files whose name is fixed stay out of it.
template <typename Row>
void name_files(std::vector<CandidateOf<Row>>& candidates) {
    Names wanted, taken;
    std::map<std::string, int> next;  // per name: the numbers below are all in use
    for (const CandidateOf<Row>& c : candidates)
        if (c.refusal.empty() && !c.fixed) wanted.add(numbered(c.name, 1), c.unpacked());
    const auto give = [&](CandidateOf<Row>& c) {
        const bool unpacked = c.unpacked();
        std::string name = numbered(c.name, 1);
        if (taken.have(name, unpacked)) {
            int& number = next.try_emplace(name_key(name), 2).first->second;
            do name = numbered(c.name, number++);
            while (taken.have(name, unpacked) || wanted.have(name, unpacked));  // never another file's own name
        }
        taken.add(name, unpacked);
        c.name = std::move(name);
    };
    // Zips last: the names of the others can matter, such as those of a disc's tracks.
    for (const bool unpacked : {false, true})
        for (CandidateOf<Row>& c : candidates)
            if (c.refusal.empty() && !c.fixed && c.unpacked() == unpacked) give(c);
}

// How the file is checked, when its row asks for `check`.
template <typename Row>
Check check_of(const CandidateOf<Row>& c, Check check) {
    if (c.is("zip") || c.is("7z") || c.is("chd") ||
        (check == Check::RomHash && c.file->sha1.empty() && c.file->md5.empty()))
        return Check::SizeOnly;
    return check;
}

// Adds a message for the player, each one once.
inline void add_ready(std::string& whenReady, std::string_view ready) {
    if (whenReady.find(ready) == std::string::npos) whenReady += (whenReady.empty() ? "" : " ") + std::string(ready);
}

}  // namespace rb
