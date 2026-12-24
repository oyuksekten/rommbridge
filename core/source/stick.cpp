// Finds the games on the memory stick. Only the PSP has this.
#ifdef RB_PSP
#include "rb/room.hpp"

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

constexpr uint64_t idAt = 0x8373;  // in an .iso: ten bytes such as "ULUS-10511"
constexpr size_t idBytes = 10;
constexpr uint64_t largestIndex = 1 << 20;

// Whether a folder or a disc with this name is SaveBridge's or this app's, or one of a file manager's folders of programs.
bool of_a_program(std::string_view name) {
    const std::string small = lower(name);
    return small.contains("savebridge") || small.contains("rommbridge") ||
           has_word("cat_apps cat_utilities cat_emulators", small);
}

// Whether a folder may be the custom firmware ARK's: with ARK as a word of its own, so not "Parkour", or FasterARK.
bool of_ark(std::string_view folder) {
    const std::string small = lower(folder);
    const auto letter = [&](size_t at) { return at < small.size() && small[at] >= 'a' && small[at] <= 'z'; };
    for (size_t at = small.find("ark"); at != small.npos; at = small.find("ark", at + 1))
        if ((at == 0 || !letter(at - 1)) && !letter(at + 3)) return true;
    return small.contains("fasterark");
}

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
    Walk(Files& files, const std::atomic<bool>& stop) : files_(files), stop_(stop) {}

    std::vector<Found> found;
    bool whole = true;  // false: stopped, or something couldn't be read

    void drive(const std::string& drive) {
        discs(drive + "/ISO", true);
        eboots(drive + "/PSP/GAME", true);
    }

private:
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

    // top: also the folders in it.
    void discs(const std::string& folder, bool top) {
        std::vector<std::string> names;
        if (stopped() || !list(folder, names)) return;
        for (const std::string& name : names) {
            if (stopped()) return;
            if (name.starts_with('.') || of_a_program(name)) continue;
            const std::string path = folder + "/" + name;
            uint64_t bytes = 0;
            const bool disc = has_word(discEndings, lower(ending_of(name)));
            const FileResult size = disc ? files_.size(path, bytes) : FileResult::Failed;
            if (size == FileResult::Ok) found.push_back({OnStick::Disc, folder, name, bytes});
            if (size != FileResult::Failed) continue;
            if (disc) not_read(path);
            if (top && !same_name(name, "VIDEO") && !of_ark(name)) discs(path, false);
        }
    }

    void eboots(const std::string& folder, bool top) {
        std::vector<std::string> names, inside;
        if (stopped() || !list(folder, names)) return;
        for (const std::string& name : names) {
            if (stopped()) return;
            const std::string path = folder + "/" + name;
            if (name.starts_with('.') || of_a_program(name) || of_ark(name) || !list(path, inside)) continue;
            const auto eboot = std::ranges::find_if(inside, [](const std::string& one) { return same_name(one, "EBOOT.PBP"); });
            if (eboot != inside.end()) add_eboot(folder, name, inside, *eboot);
            else if (top) eboots(path, false);
        }
    }

    void add_eboot(const std::string& folder, const std::string& name, const std::vector<std::string>& inside, const std::string& eboot) {
        const bool onlyGame = std::ranges::all_of(inside, [](const std::string& one) {
            return same_name(one, "EBOOT.PBP") || same_name(one, "KEYS.BIN") || same_name(one, "DOCUMENT.DAT");
        });
        if (!onlyGame) return;
        const std::string path = folder + "/" + name + "/";
        start_.resize(pbpStartBytes);
        size_t got = 0;
        const FileResult result = files_.read(path + eboot, 0, start_.data(), start_.size(), got);
        if (result == FileResult::Failed) not_read(path + eboot);
        if (result != FileResult::Ok) return;
        std::optional<Sfo> sfo = read_sfo(std::string_view(start_).substr(0, got));
        if (!sfo || (sfo->category != "ME" && sfo->category != "EG")) return;
        uint64_t all = 0, bytes = 0;
        for (const std::string& one : inside) {
            if (files_.size(path + one, bytes) != FileResult::Ok) return not_read(path + one);
            all += bytes;
        }
        found.push_back({OnStick::Eboot, folder, name, all, std::move(*sfo)});
    }

    Files& files_;
    const std::atomic<bool>& stop_;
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

}  // namespace

bool Stick::scan(const Folders& folders, const std::atomic<bool>& stop) {
    games_.clear();
    Walk walk(files_, stop);
    walk.drive(std::ranges::contains(gameDrives, folders.drive) ? folders.drive : games_drive());

    Index index(files_);
    std::map<std::string, Index::Disc> known;
    std::vector<Installed> games;
    for (const Found& one : walk.found) {
        Installed game{one.kind, one.path(), one.bytes, key_of_name(one.name), one.sfo.title};
        std::string id = one.sfo.discId;
        if (one.kind == OnStick::Disc) game.title = clean(stem_of(one.name));
        if (one.kind == OnStick::Disc && same_text(ending_of(one.name), "iso")) {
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

bool Stick::has(const GameKey& key) const {
    return std::ranges::any_of(games_, [&](const Installed& game) { return same_game(game.key, key); });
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
