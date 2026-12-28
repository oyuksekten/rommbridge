// Finds the games on the memory stick. Only the PSP has this.
#ifdef RB_PSP
#include "making_room.hpp"

#include "place_names.hpp"
#include "rb/sha1.hpp"
#include "sfo.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t idAt = 0x8373;  // in an .iso: ten bytes such as "ABCD-12345"
constexpr size_t idBytes = 10;
constexpr uint64_t largestIndex = 1 << 20;

// The rule of the folders that games are saved in, so that each of those is listed.
bool of_a_program(std::string_view name, bool folder) { return program_in(name, folder) != name.npos; }

// The folder itself, the one above it, and what a Mac adds for each file. A game's own name can start with a dot too.
bool no_name(std::string_view name) { return name == "." || name == ".." || name.starts_with("._"); }

// By the names alone: a file that can be a disc, a folder that can hold discs, and one that can be an EBOOT game's or hold
// such folders. The last two aren't true for the folders of programs.
bool can_be_disc(std::string_view name) {
    return !no_name(name) && !of_a_program(name, false) && has_word(discEndings, lower(ending_of(name)));
}
bool can_hold_discs(std::string_view name) { return !no_name(name) && !same_name(name, "VIDEO") && !of_a_program(name, true); }
bool can_hold_eboots(std::string_view name) { return !no_name(name) && !of_a_program(name, true); }
// What isn't even told to be there: this app, and the videos.
bool is_left_out(std::string_view name) { return no_name(name) || lower(name).contains("rommbridge") || same_name(name, "VIDEO"); }

struct Found {
    OnStick kind;
    std::string folder, name;  // of an Eboot: name is its own folder's
    uint64_t bytes;
    Sfo sfo = {};
    std::string path() const { return folder + "/" + name; }
};

// One pass over the games of a drive.
class Walk {
public:
    // only: when it isn't empty, nothing is looked at but the game with this path. others: where to put what may not be deleted.
    Walk(Files& files, const std::atomic<bool>& stop, std::string only = {}, std::vector<Stick::Other>* others = nullptr)
        : files_(files), stop_(stop), only_(std::move(only)), others_(others) {}

    std::vector<Found> found;
    bool whole = true;  // false: stopped, or something couldn't be read

    void drive(const std::string& drive) {
        discs(drive + "/ISO", true);
        eboots(drive + "/PSP/GAME", true);
    }

private:
    // Whether it is the one that is looked for, or a folder on the way to it.
    bool on_the_way(const std::string& path) const {
        return only_.empty() || same_name(path, only_) ||
               (only_.size() > path.size() && only_[path.size()] == '/' && same_name(std::string_view(only_).substr(0, path.size()), path));
    }

    bool stopped() {
        if (stop_) whole = false;
        return stop_;
    }

    // Whether it is a folder that could be read.
    bool list(const std::string& path, std::vector<std::string>& names) {
        const FileResult result = files_.list(path, names);
        uint64_t bytes = 0;
        if (result == FileResult::Failed && files_.size(path, bytes) != FileResult::Ok) whole = false;
        return result == FileResult::Ok;
    }

    // After a call for a file failed: when it is no file but a folder, nothing went wrong.
    void not_read(const std::string& path) {
        std::vector<std::string> names;
        if (files_.list(path, names) != FileResult::Ok) whole = false;
    }

    void leave_out(OnStick kind, std::string path) {
        if (others_) others_->push_back({kind, std::move(path)});
    }

    // top: also the folders in it. ours: no file in it may be deleted, but they are told all the same.
    void discs(const std::string& folder, bool top, bool ours = true) {
        std::vector<std::string> names;
        if (stopped() || !on_the_way(folder) || !list(folder, names)) return;
        for (const std::string& name : names) {
            if (stopped()) return;
            const std::string path = folder + "/" + name;
            if (!on_the_way(path)) continue;
            if (others_ && !is_left_out(name)) {
                const bool isDisc = has_word(discEndings, lower(ending_of(name)));
                if (isDisc && (!ours || !can_be_disc(name))) leave_out(OnStick::Disc, path);
                else if (!isDisc && top && !can_hold_discs(name)) discs(path, false, false);
            }
            if (!ours) continue;
            uint64_t bytes = 0;
            const bool disc = can_be_disc(name);
            const FileResult size = disc ? files_.size(path, bytes) : FileResult::Failed;
            if (size == FileResult::Ok) found.push_back({OnStick::Disc, folder, name, bytes});
            if (size != FileResult::Failed) continue;
            if (disc) not_read(path);
            if (top && can_hold_discs(name)) discs(path, false);
        }
    }

    void eboots(const std::string& folder, bool top, bool ours = true) {
        std::vector<std::string> names, inside;
        if (stopped() || !on_the_way(folder) || !list(folder, names)) return;
        for (const std::string& name : names) {
            if (stopped()) return;
            const std::string path = folder + "/" + name;
            const bool may = ours && can_hold_eboots(name);
            if (!may && (!others_ || is_left_out(name))) continue;
            if (!on_the_way(path) || !list(path, inside)) continue;
            const auto eboot = std::ranges::find_if(inside, [](const std::string& one) { return same_name(one, "EBOOT.PBP"); });
            if (eboot == inside.end()) {
                if (top) eboots(path, false, may);
            } else if (!may || !add_eboot(folder, name, inside, *eboot)) {
                leave_out(OnStick::Eboot, path);
            }
        }
    }

    // False when it isn't a game that may be deleted. When something couldn't be read, that isn't known.
    bool add_eboot(const std::string& folder, const std::string& name, const std::vector<std::string>& inside, const std::string& eboot) {
        const bool onlyGame = std::ranges::all_of(inside, [](const std::string& one) {
            return same_name(one, "EBOOT.PBP") || same_name(one, "KEYS.BIN") || same_name(one, "DOCUMENT.DAT");
        });
        if (!onlyGame) return false;
        const std::string path = folder + "/" + name + "/";
        start_.resize(pbpStartBytes);
        size_t got = 0;
        const FileResult result = files_.read(path + eboot, 0, start_.data(), start_.size(), got);
        if (result == FileResult::Failed) not_read(path + eboot);
        if (result != FileResult::Ok) return true;
        std::optional<Sfo> sfo = read_sfo(std::string_view(start_).substr(0, got));
        if (!sfo || (sfo->category != "ME" && sfo->category != "EG")) return false;
        uint64_t all = 0, bytes = 0;
        for (const std::string& one : inside) {
            if (files_.size(path + one, bytes) != FileResult::Ok) return not_read(path + one), true;
            all += bytes;
        }
        found.push_back({OnStick::Eboot, folder, name, all, std::move(*sfo)});
        return true;
    }

    Files& files_;
    const std::atomic<bool>& stop_;
    const std::string only_;
    std::vector<Stick::Other>* const others_;
    std::string start_;
};

// The ids of the .iso files that were read before, so that a scan needn't read them again: a line with the SHA-1 of all that
// follows, then for each disc its size, its id and its path.
class Index {
public:
    struct Disc {
        uint64_t bytes = 0;
        std::string id;  // empty when the disc has none
    };
    std::map<std::string, Disc> discs;  // by name_key of the path

    explicit Index(Files& files) : files_(files) {
        uint64_t bytes = 0;
        size_t got = 0;
        if (files_.size(path_, bytes) != FileResult::Ok || bytes > largestIndex) return;
        text_.resize(static_cast<size_t>(bytes));
        if (files_.read(path_, 0, text_.data(), text_.size(), got) != FileResult::Ok) got = 0;
        text_.resize(got);
        const auto [check, lines] = split(text_, '\n');
        if (!lines || check != check_of(*lines)) return;
        std::optional<std::string_view> rest = lines;
        while (rest && !rest->empty()) {
            const auto [line, others] = split(*rest, '\n');
            const auto [size, more] = split(line, '\t');
            const auto [id, path] = split(more.value_or(""), '\t');
            if (const auto value = number<uint64_t>(size); value && path) discs[std::string(*path)] = {*value, std::string(id)};
            rest = others;
        }
    }

    // When it can't be written, the next scan only takes longer.
    void save() {
        std::string lines;
        for (const auto& [path, disc] : discs)
            if (safe_in_header(path)) lines += std::to_string(disc.bytes) + '\t' + disc.id + '\t' + path + '\n';
        const std::string text = check_of(lines) + '\n' + lines;
        if (text != text_ && !(lines.empty() && text_.empty())) files_.write_atomic(path_, text);
    }

private:
    static std::string check_of(std::string_view lines) {
        Sha1 sha1;
        sha1.add(lines.data(), lines.size());
        const auto hash = sha1.done();
        return hex(hash.data(), hash.size());
    }

    Files& files_;
    const std::string path_ = data_folder() + "/discs.tsv";
    std::string text_;
};

// The id in an .iso, empty without one. Nothing when it couldn't be read.
std::optional<std::string> id_of_iso(Files& files, const std::string& path) {
    char text[idBytes];
    size_t got = 0;
    if (files.read(path, idAt, text, sizeof text, got) != FileResult::Ok) return {};
    std::string id(text, got);
    if (got != idBytes || id[4] != '-') return "";
    id.erase(4, 1);
    return is_disc_id(id) ? id : "";
}

// Without the id that only a disc itself has.
Installed installed(const Found& one) {
    Installed game{one.kind, one.path(), one.bytes, key_of_name(one.name), one.sfo.title};
    if (one.kind == OnStick::Disc) game.title = clean(stem_of(one.name));
    if (is_disc_id(one.sfo.discId)) game.key.id = one.sfo.discId;
    return game;
}
bool has_own_id(const Found& one) { return one.kind == OnStick::Disc && same_text(ending_of(one.name), "iso"); }

}  // namespace

bool can_hold_games(OnStick kind, std::string_view folder) {
    return kind == OnStick::Disc ? can_hold_discs(folder) : can_hold_eboots(folder);
}

namespace {

// The player chooses the folders of these games, so any can be one but those of saves, of the PSP itself and of these two apps.
bool can_be_retro(std::string_view path) {
    const auto drive = std::ranges::find_if(gameDrives, [&](std::string_view one) { return same_name(drive_of(path), one); });
    if (drive == std::end(gameDrives) || !path.substr(drive->size()).starts_with('/')) return false;
    std::string_view rest = path.substr(drive->size() + 1), top;
    for (int depth = 0;; ++depth) {
        const auto [name, below] = split(rest, '/');
        if (name.empty() || no_name(name)) return false;
        const bool ofPsp = depth == 1 && same_text(top, "PSP");
        if (!below) return depth > 0 && !ofPsp && !stem_of(name).empty() && retro_ending(lower(ending_of(name)));
        const std::string small = lower(name);
        if (small.contains("savebridge") || small.contains("rommbridge") || (depth == 0 && small == "seplugins") || (ofPsp && small != "game") ||
            has_word("save saves savedata state states savestate savestates", small))
            return false;
        if (depth == 0) top = name;
        rest = *below;
    }
}

}  // namespace

bool may_be_deleted(OnStick kind, std::string_view path) {
    if (kind == OnStick::Retro) return can_be_retro(path);
    if (kind == OnStick::Package) return false;
    const bool disc = kind == OnStick::Disc;
    for (const std::string_view drive : gameDrives) {
        const std::string root = std::string(drive) + (disc ? "/ISO/" : "/PSP/GAME/");
        if (path.size() < root.size() || !same_name(path.substr(0, root.size()), root)) continue;
        const auto [first, second] = split(path.substr(root.size()), '/');
        const std::string_view name = second.value_or(first);
        if (first.empty() || name.empty() || name.contains('/')) return false;
        if (second && !(disc ? can_hold_discs(first) : can_hold_eboots(first))) return false;
        return disc ? can_be_disc(name) : can_hold_eboots(name);
    }
    return false;
}

std::optional<Installed> find_game(Files& files, const std::string& path, bool& whole) {
    whole = true;
    const std::atomic<bool> never = false;
    Walk walk(files, never, path);
    walk.drive(std::string(drive_of(path)));
    std::erase_if(walk.found, [&](const Found& one) { return !same_name(one.path(), path); });
    whole = walk.whole;
    if (walk.found.size() != 1) return {};
    Installed game = installed(walk.found[0]);
    if (!has_own_id(walk.found[0])) return game;
    // Never from the index: that can be about another disc of the same size.
    const std::optional<std::string> id = id_of_iso(files, game.path);
    whole = whole && id;
    if (id && !id->empty()) game.key.id = *id;
    return game;
}

bool Stick::scan(const Folders& folders, const std::atomic<bool>& stop) {
    games_.clear();
    others_.clear();
    Walk walk(files_, stop, {}, &others_);
    walk.drive(std::ranges::contains(gameDrives, folders.drive) ? folders.drive : games_drive());

    Index index(files_);
    std::map<std::string, Index::Disc> known;
    std::vector<Installed> games;
    for (const Found& one : walk.found) {
        Installed game = installed(one);
        std::string id;
        if (has_own_id(one)) {
            const std::string key = name_key(game.path);
            const auto before = index.discs.find(key);
            if (before != index.discs.end() && before->second.bytes == one.bytes) {
                id = before->second.id;
                known[key] = before->second;
            } else if (stop) {
                walk.whole = false;
                break;
            } else if (const auto read = id_of_iso(files_, game.path)) {
                id = *read;
                known[key] = {one.bytes, id};
            } else {
                walk.whole = false;
            }
        }
        if (is_disc_id(id)) game.key.id = id;
        games.push_back(std::move(game));
    }
    // After a pass that isn't whole, a disc that wasn't seen can still be there.
    if (!walk.whole) known.merge(index.discs);
    index.discs = std::move(known);
    index.save();

    std::ranges::sort(games, [](const Installed& a, const Installed& b) {
        return a.bytes != b.bytes ? a.bytes > b.bytes : a.path < b.path;
    });
    games_ = std::move(games);
    return walk.whole && !stop;
}

void Stick::look_at(const std::string& path) {
    games_.clear();
    others_.clear();
    bool whole = false;
    if (std::optional<Installed> game = find_game(files_, path, whole)) games_.push_back(std::move(*game));
}
void Stick::forget(std::string_view path) {
    std::erase_if(games_, [&](const Installed& game) { return same_name(game.path, path); });
}
const Installed* Stick::find(const GameKey& key) const {
    const auto game = std::ranges::find_if(games_, [&](const Installed& one) { return same_game(one.key, key); });
    return game == games_.end() ? nullptr : &*game;
}

const Installed* Stick::find(const Rom& rom) const {
    GameKey key = key_of(rom);
    bool known = false;
    for (const RomFile& file : rom.files) {
        if (file.leftOut || !is_disc_id(file.discId)) continue;
        known = true;
        key.id = file.discId;
        if (const Installed* game = find(key)) return game;
    }
    return known ? nullptr : find(key);
}

Folders find_folders(Files& files, std::string_view drive, const std::atomic<bool>* stop) {
    Folders result{{}, std::string(drive)};
    const std::atomic<bool> never = false;
    Walk walk(files, stop ? *stop : never);
    walk.drive(result.drive);
    // The usual one, unless another has more.
    const auto most = [&](const std::string& usual, OnStick kind, std::string_view category) {
        std::map<std::string, int> count;
        for (const Found& one : walk.found)
            if (one.kind == kind && one.sfo.category == category) ++count[one.folder];
        std::string best = usual;
        for (const auto& [folder, games] : count)
            if (games > count[best]) best = folder;
        return best;
    };
    result.discs = most(result.drive + "/ISO", OnStick::Disc, "");
    result.psOne = most(result.drive + "/PSP/GAME", OnStick::Eboot, "ME");
    result.pspEboots = most(result.drive + "/PSP/GAME", OnStick::Eboot, "EG");
    return result;
}

}  // namespace rb
#endif
