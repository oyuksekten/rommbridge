#include "delete_game.hpp"

#ifdef RB_PSP
#include "making_room.hpp"
#include "place_names.hpp"
#include "rb/console.hpp"

#include <algorithm>
#include <set>

namespace rb {
namespace {

constexpr std::string_view ebootName = "EBOOT.PBP";

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }

// Collects the parts of one game. Once one has to stay, nothing more is looked at.
class Collector {
public:
    Collector(Files& files, const Rom& rom, const std::string& origin, const RemovalLook& look) : files_(files), look_(look), origin_(origin) {
        item_.rom = rom;
        // What the player left out of the next download can be here all the same.
        for (RomFile& file : item_.rom.files) file.leftOut = false;
        item_.place = place(item_.rom, look.folders);
        if (item_.rom.fsName.empty() && !item_.rom.files.empty()) item_.rom.fsName = item_.rom.files[0].name;
        result_.game = {.rom = rom.id, .origin = origin};
    }

    Removal collect() {
        if (item_.rom.fsName.empty()) stay(Stays::NotHere);  // no game has no name
        else if (of_psp(item_.rom.platformSlug)) of_the_stick();
        else retro();
        if (good() && result_.game.parts.empty()) stay(Stays::NotHere);
        for (size_t i = 0; good() && i < result_.game.parts.size(); ++i) check(result_.game.parts[i]);
        if (!good()) result_.game.parts.clear();
        return std::move(result_);
    }

private:
    bool good() const { return result_.stays == Stays::No; }
    void stay(Stays why, std::string_view path = {}) {
        result_.stays = why;
        result_.path = path;
    }
    void add(Deletion part) {
        result_.bytes += part.bytes;
        result_.game.parts.push_back(std::move(part));
    }
    // Whether the app has put this file there.
    bool ours(const std::string& path, uint64_t bytes) const { return look_.placed({item_.rom.id, origin_, path, bytes}); }

    // ---- Games of the PSP and PS1

    void of_the_stick() {
        if (!look_.stick || !look_.whole) return stay(Stays::Unread);
        std::string missing;  // one that the scan saw
        for (const Installed& game : look_.stick->games()) {
            // A disc is always a PSP's, also when a PS1 game has the same name.
            if (game.kind == OnStick::Disc && item_.rom.platformSlug == "psx") continue;
            if (!in_download(item_, game.path, game.key)) continue;
            uint64_t bytes = 0;
            const bool eboot = game.kind == OnStick::Eboot;
            const std::string file = eboot ? game.path + "/" + std::string(ebootName) : game.path;
            const FileResult found = files_.size(file, bytes);
            if (found == FileResult::Failed) return stay(Stays::Unread);
            if (found == FileResult::Missing) {
                missing = game.path;
                continue;
            }
            if (!eboot && bytes != game.bytes) return stay(Stays::Changed, game.path);
            if (!ours(file, bytes)) {
                if (!is_of_romm(game, bytes)) return stay(Stays::OtherSize, game.path);
                if (!has_its_name(game)) return stay(Stays::OtherName, game.path);
            }
            add(deletion_of(game));
        }
        if (!missing.empty()) return stay(result_.game.parts.empty() ? Stays::NotHere : Stays::Changed, missing);
        // The scan leaves out a folder that holds something else too, such as an update.
        for (const auto& [file, to] : item_.place.files) {
            const bool eboot = same_name(to.name, ebootName);
            const std::string path = eboot ? to.folder : to.folder + "/" + to.name;
            uint64_t bytes = 0;
            if (std::ranges::any_of(result_.game.parts, [&](const Deletion& part) { return same_name(part.path, path); })) continue;
            const FileResult found = files_.size(to.folder + "/" + to.name, bytes);
            if (found == FileResult::Ok && !beside(to)) return stay(eboot ? Stays::OtherFiles : Stays::OtherSize, path);
        }
    }
    static bool beside(const Place& to) { return same_name(to.name, "KEYS.BIN") || same_name(to.name, "DOCUMENT.DAT"); }
    // bytes: of the file that makes it a game.
    bool is_of_romm(const Installed& game, uint64_t bytes) const {
        return std::ranges::any_of(item_.place.files, [&](const auto& one) {
            const auto& [file, to] = one;
            const bool eboot = same_name(to.name, ebootName);
            if (file.size != bytes || bytes == 0 || eboot != (game.kind == OnStick::Eboot) || beside(to)) return false;
            if (!eboot && !same_text(ending_of(to.name), ending_of(game.path))) return false;
            const std::string id = file.discId.empty() ? key_of_name(file.name).id : file.discId;
            return id.empty() || game.key.id.empty() || id == game.key.id;
        });
    }

    // Not when only the disc id says that it is this game.
    bool has_its_name(const Installed& game) const {
        return has_name(game, key_of(item_.rom).stem) || std::ranges::any_of(item_.place.files, [&](const auto& one) {
                   const auto& [file, to] = one;
                   if (beside(to)) return false;
                   const std::string_view name = same_name(to.name, ebootName) ? name_of(to.folder) : std::string_view(to.name);
                   return has_name(game, key_of_name(file.name).stem) || has_name(game, key_of_name(name).stem);
               });
    }

    // ---- Of the other consoles

    void retro() {
        std::set<std::string> listed;
        for (const auto& [file, to] : item_.place.files) {
            if (!listed.insert(name_key(to.folder)).second) continue;
            std::vector<std::string> names;
            if (files_.list(to.folder, names) == FileResult::Failed) return stay(Stays::Unread);
            for (const std::string& name : names) {
                if (is_named_like_it(to.folder, name)) add_rom(to.folder, name);
                if (!good()) return;
            }
        }
    }
    // Those that count as this game in the list too. A save beside it has another ending.
    bool is_named_like_it(const std::string& folder, const std::string& name) const {
        return game_ending(lower(ending_of(name))) && std::ranges::any_of(item_.place.files, [&](const auto& file) {
                   return same_name(file.second.folder, folder) && key_of_name(file.second.name).stem == key_of_name(name).stem;
               });
    }
    void add_rom(const std::string& folder, const std::string& name) {
        const std::string path = folder + "/" + name;
        uint64_t bytes = 0;
        std::vector<std::string> inside;
        const FileResult found = files_.size(path, bytes);
        if (found == FileResult::Failed && files_.list(path, inside) == FileResult::Ok) return;
        if (found == FileResult::Failed) return stay(Stays::Unread);
        if (found == FileResult::Missing || (bytes == 0 && same_text(ending_of(name), "zip"))) return;
        const bool same = bytes > 0 && std::ranges::any_of(item_.place.files, [&](const auto& file) {
                              return file.first.size == bytes && same_name(file.second.folder, folder) && same_name(file.second.name, name);
                          });
        if (!same && !ours(path, bytes)) return stay(Stays::OtherSize, path);
        if (!may_be_deleted(OnStick::Retro, path)) return stay(Stays::OtherFolder, path);
        add({.kind = OnStick::Retro, .path = path, .bytes = bytes});
    }

    // As it is on the drive now, because the scan can be old.
    void check(const Deletion& part) {
        for (const Item& item : look_.downloads) {
            if (item.state == State::Ready) continue;
            const bool same = item.rom.id == item_.rom.id && (item.origin.empty() || item.origin == origin_);
            if (same || in_download(item, part.path, part.key)) return stay(Stays::Download, part.path);
        }
        if (std::ranges::any_of(look_.ticked, [&](const Deletion& one) { return same_name(one.path, part.path); }))
            return stay(Stays::Ticked, part.path);
        std::vector<std::string> found;
        const Look now = look_again(files_, part, found);
        if (now != Look::Same) stay(now == Look::Unread ? Stays::Unread : Stays::Changed, part.path);
    }

    Files& files_;
    const RemovalLook& look_;
    const std::string origin_;
    Item item_;  // as if all of it were to be downloaded
    Removal result_;
};

}  // namespace

Removal plan_removal(Files& files, const Rom& rom, const std::string& origin, const RemovalLook& look) { return Collector(files, rom, origin, look).collect(); }

std::string stays_text(Stays why, std::string_view path, std::string_view drive) {
    const std::string file(name_of(path));
    switch (why) {
        case Stays::No: return "";
        case Stays::NotHere: return about_drive("This game isn't on the memory stick any more.", drive);
        case Stays::Unread: return about_drive("The memory stick can't be read now, so the game stays.", drive);
        case Stays::Download: return "It stays, because an unfinished download is this game or may be.";
        case Stays::Ticked: return "It stays, because it is ticked to make room for a download.";
        case Stays::OtherSize: return "It stays, because " + (file.empty() ? "its file" : file) + " may be something else: it doesn't match RomM's file.";
        case Stays::OtherName: return "It stays, because " + (file.empty() ? "its file" : file) + " has another name than RomM's file. It may be your own version.";
        case Stays::SameFile: return "Its file goes with another game.";
        case Stays::OtherFiles: return "It stays, because its folder holds other files too.";
        case Stays::OtherFolder: return "It stays, because RomMBridge deletes nothing in its folder.";
        case Stays::Changed: return about_drive("It stays, because it has changed on the memory stick.", drive);
        case Stays::Failed: return "It couldn't be deleted. Try again.";
    }
    return "";
}
std::string stays_note(Stays why) {
    switch (why) {
        case Stays::No: return "";
        case Stays::NotHere: return "not here any more";
        case Stays::Unread: return "can't be read now";
        case Stays::Download: return "in your downloads";
        case Stays::Ticked: return "ticked to make room";
        case Stays::OtherSize: return "doesn't match RomM's";
        case Stays::OtherName: return "a file with another name";
        case Stays::SameFile: return "its file goes with another game";
        case Stays::OtherFiles: return "other files in its folder";
        case Stays::OtherFolder: return "not in this folder";
        case Stays::Changed: return "it has changed";
        case Stays::Failed: return "couldn't be deleted";
    }
    return "";
}

}  // namespace rb
#endif
