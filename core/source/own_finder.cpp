#include "own_finder.hpp"

#ifdef RB_PSP
#include "game_facts.hpp"
#include "place_names.hpp"
#include "text.hpp"
#include "update_files.hpp"

#include <algorithm>

namespace rb {
namespace {

// In one step: Play waits for the end of it. A size is one short call for the drive, a file to read about five.
constexpr size_t sizesAtOnce = 25, gamesAtOnce = 50, filesAtOnce = 4, romsAtOnce = 100;
// Files that are looked at. With more, those that go aren't noticed.
constexpr size_t mostFound = 2 * OwnGames::most;

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }

// What the PSP's own menu wouldn't show either. For this app itself see is_this_app.
bool hidden(std::string_view name) {
    const std::string small = lower(name);
    return small.starts_with('.') || small.starts_with("__sce__") || small.starts_with("%__sce__") || small.starts_with("__macosx");
}
bool in_hidden(std::string_view path) {
    for (std::optional<std::string_view> rest = path; rest;) {
        const auto [name, others] = split(*rest, '/');
        if (hidden(name)) return true;
        rest = others;
    }
    return false;
}

// The font has Latin, Greek and Cyrillic letters. From here on it draws only empty boxes, as for Japanese ones.
bool only_boxes(std::string_view text) {
    return std::ranges::any_of(text, [](char c) { return static_cast<uint8_t>(c) >= 0xE3; });
}
// The game's own title, unless its file has a better one.
std::string name_for(const std::string& title, std::string file) {
    return title.empty() || (only_boxes(title) && !only_boxes(file)) ? std::move(file) : title;
}

}  // namespace

void OwnFinder::begin(const Stick& stick, bool whole, std::vector<OwnGames::Console> consoles) {
    stop();
    whole_ = whole;
    const auto left_out = [&](std::string_view path, OnStick kind) {
        if (in_hidden(path)) return true;
        if (kind == OnStick::Disc) return false;
        const std::optional<bool> own = is_this_app(*files_, path);
        whole_ = whole_ && own;  // else it would be taken away, and it can be the player's
        return own.value_or(true);
    };
    for (const Installed& game : stick.games())
        if (!left_out(game.path, game.kind)) found_.push_back({game.kind == OnStick::Disc ? OwnGame::Disc : OwnGame::Eboot, game.path, game.bytes, {}, game.key.id});
    // The PSP's updates are put into the folder UPDATE.
    for (const Stick::Other& other : stick.others())
        if (!left_out(other.path, other.kind) && !(other.kind == OnStick::Eboot && same_text(name_of(other.path), "UPDATE")))
            found_.push_back({other.kind == OnStick::Disc ? OwnGame::Disc : OwnGame::Eboot, other.path, 0});
    cut();
    consoles_ = std::move(consoles);
    stage_ = Stage::Folders;
}

// The files that this console takes. Two consoles can have one folder: the first one that takes a file gets it.
void OwnFinder::list(const OwnGames::Console& console) {
    std::vector<Listed> files;
    const FileResult result = files_->list_kinds(console.folder, files);
    if (result == FileResult::Failed) whole_ = false;
    if (result != FileResult::Ok) return;
    const std::string_view endings = zip_endings(console.slug);
    for (const Listed& file : files) {
        const std::string ending = lower(ending_of(file.name));
        // An .md can also be something to read.
        if (file.kind != FileKind::File || file.bytes == 0 || (ending != "zip" && !has_word(endings, ending)) || hidden(file.name) ||
            same_text(stem_of(file.name), "readme"))
            continue;
        if (found_.size() > mostFound) break;
        found_.push_back({OwnGame::Rom, console.folder + "/" + file.name, file.bytes, console.slug});
    }
    cut();
}
void OwnFinder::cut() {
    if (found_.size() <= mostFound) return;
    found_.erase(found_.begin() + static_cast<std::ptrdiff_t>(mostFound), found_.end());
    whole_ = false;
}

// Leaves only the new ones in found_.
OwnFinder::Change OwnFinder::compare(const OwnGames& games) {
    const auto path_first = [](const auto& one) { return std::pair(name_key(one.path), one.kind); };
    std::ranges::stable_sort(found_, {}, path_first);
    const auto same = std::ranges::unique(found_, {}, [](const Candidate& one) { return name_key(one.path); });
    found_.erase(same.begin(), same.end());
    std::vector<std::string> paths;
    for (const Candidate& one : found_) paths.push_back(name_key(one.path));
    std::vector<bool> known(found_.size());
    Change change;
    for (size_t place = 0; place < games.size(); ++place) {
        const OwnGame game = *games.entry(place);
        const std::string path = name_key(game.path);
        const auto at = std::ranges::lower_bound(paths, path);
        const bool here = at != paths.end() && *at == path;
        if (!here && !whole_) continue;
        const auto found = static_cast<size_t>(at - paths.begin());
        const auto same_file = [&](const Candidate& now) {
            // The disc's id couldn't be read before.
            return now.bytes == game.bytes && !game.unread && (now.id.empty() || now.id == game.id) && (game.kind != OwnGame::Rom || now.slug == game.slug);
        };
        // Without its size nothing is known of it now.
        const bool stays = here && (found_[found].bytes == 0 || same_file(found_[found]));
        if (stays) known[found] = true;
        else change.gone.push_back(path);
    }
    std::ranges::sort(change.gone);
    // More than there is room for needn't be read, at this start and at each later one.
    const size_t room = OwnGames::most - std::min(OwnGames::most, games.size() - change.gone.size());
    std::vector<Candidate> fresh;
    for (size_t i = 0; i < found_.size() && fresh.size() < room; ++i)
        if (!known[i] && found_[i].bytes > 0) fresh.push_back(std::move(found_[i]));
    found_ = std::move(fresh);
    return change;
}

// Nothing when it isn't known now what it is.
std::optional<OwnGame> OwnFinder::read(const Candidate& one) {
    OwnGame game{.kind = one.kind, .path = one.path, .bytes = one.bytes, .slug = one.slug, .id = one.id};
    const std::string_view name = name_of(one.path);
    if (one.kind == OwnGame::Rom) {
        game.title = bare_name(stem_of(name));
        return game;
    }
    const std::optional<GameFacts> facts = facts_of(*files_, file_of(one.kind, one.path));
    if (one.kind == OwnGame::Disc) {
        game.slug = "psp";
        game.unread = !facts;
        // The scan reads only that of an .iso.
        if (facts && game.id.empty() && is_disc_id(facts->id)) game.id = facts->id;
        game.title = name_for(facts ? facts->title : "", bare_name(stem_of(name)));
        return game;
    }
    if (!facts) return {};
    game.slug = facts->category == "ME" ? "psx" : "psp";
    game.program = facts->category == "MG";
    game.other = !game.program && facts->category != "ME" && facts->category != "EG";
    game.title = game.other ? "" : name_for(facts->title, clean(name));
    if (game.id.empty() && is_disc_id(facts->id)) game.id = facts->id;
    return game;
}

OwnFinder::Change OwnFinder::step(const OwnGames& games, const MyGames& romms, const Folders& folders) {
    Change change;
    const auto next = [&](Stage stage) {
        stage_ = stage;
        at_ = 0;
    };
    switch (stage_) {
        case Stage::None: break;
        case Stage::Folders:
            if (at_ < consoles_.size()) list(consoles_[at_++]);
            else next(Stage::Sizes);
            break;
        case Stage::Sizes: {
            size_t asked = 0;
            for (; at_ < found_.size() && asked < sizesAtOnce; ++at_) {
                Candidate& one = found_[at_];
                if (one.bytes != 0) continue;
                ++asked;
                if (files_->size(file_of(one.kind, one.path), one.bytes) == FileResult::Failed) one.bytes = 0;
            }
            if (at_ >= found_.size()) next(Stage::Compare);
            break;
        }
        case Stage::Compare:
            change = compare(games);
            next(found_.empty() ? Stage::None : Stage::Romms);
            break;
        case Stage::Romms: {
            // By their ids, because one can go between two steps.
            int id = romms.id_after(lastRomm_);
            for (size_t games = 0; id != 0 && games < gamesAtOnce; ++games, id = romms.id_after(id)) {
                if (const std::optional<Game> game = romms.game(id)) romms_.add(*game, folders);
                lastRomm_ = id;
            }
            if (id == 0) next(Stage::Read);
            break;
        }
        case Stage::Read: {
            for (size_t files = 0, all = 0; at_ < found_.size() && files < filesAtOnce && all < romsAtOnce; ++at_, ++all) {
                files += found_[at_].kind != OwnGame::Rom;
                if (std::optional<OwnGame> game = read(found_[at_])) {
                    const int rom = romms_.find(*game);
                    change.fresh.emplace_back(std::move(*game), rom);
                }
            }
            if (at_ >= found_.size()) next(Stage::None);
            break;
        }
    }
    if (stage_ == Stage::None) stop();
    return change;
}

}  // namespace rb
#endif
