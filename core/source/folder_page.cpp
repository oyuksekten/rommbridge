#include "folder_page.hpp"

#ifdef RB_PSP
#include "making_room.hpp"
#include "place_names.hpp"
#include "psp_text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t largestFileOfFolders = 64 << 10;
constexpr std::string_view firstLine = "folders 1", lastLine = "end";
constexpr char looking[] = "Looking at the memory stick";

std::string path_of_file() { return data_folder() + "/folders.txt"; }

bool is_folder(Files& files, const std::string& path) {
    std::vector<std::string> names;
    uint64_t bytes = 0;
    return files.size(path, bytes) == FileResult::Failed && files.list(path, names) == FileResult::Ok;
}

const char* drive_text(std::string_view drive) { return drive == "ef0:" ? "System storage" : "Memory stick"; }

}  // namespace

std::optional<Folders> load_folders(Files& files, bool& unread) {
    std::string text(largestFileOfFolders, '\0');
    size_t got = 0;
    const FileResult result = files.read(path_of_file(), 0, text.data(), text.size(), got);
    unread = result == FileResult::Failed;
    if (result != FileResult::Ok) return {};
    text.resize(got);
    Folders folders;
    bool whole = false;
    std::optional<std::string_view> rest = split(text, '\n').second;
    if (split(text, '\n').first != firstLine) return {};
    while (rest && !whole) {
        const auto [line, others] = split(*rest, '\n');
        const auto [key, value] = split(line, '\t');
        const std::string path(value.value_or(""));
        if (line == lastLine) whole = true;
        else if (key == "drive") folders.drive = path;
        else if (key == "discs") folders.discs = path;
        else if (key == "ps1") folders.psOne = path;
        else if (key == "eboots") folders.pspEboots = path;
        else if (key.starts_with("console ")) folders.retro[std::string(key.substr(8))] = path;
        rest = others;
    }
    if (!whole || !std::ranges::contains(gameDrives, folders.drive)) return {};
    return folders;
}

bool save_folders(Files& files, const Folders& folders) {
    std::string text = std::string(firstLine) + "\n";
    const auto add = [&](const std::string& key, const std::string& value) {
        if (!value.empty() && safe_in_header(key) && safe_in_header(value)) text += key + '\t' + value + '\n';
    };
    add("drive", folders.drive.empty() ? games_drive() : folders.drive);  // without it the file isn't accepted
    add("discs", folders.discs);
    add("ps1", folders.psOne);
    add("eboots", folders.pspEboots);
    for (const auto& [slug, folder] : folders.retro) add("console " + slug, folder);
    return files.write_atomic(path_of_file(), text + std::string(lastLine) + "\n");
}

std::vector<FolderChoice> folder_choices(const Folders& chosen, const std::vector<Platform>& consoles, bool bothDrives) {
    const Folders now = with_usual_folders(chosen);
    std::vector<FolderChoice> choices;
    if (bothDrives) choices.push_back({FolderChoice::Drive, "Save games on", {}, now.drive, now.drive});
    choices.push_back({FolderChoice::Discs, "PSP games", {}, now.discs, now.drive + "/ISO"});
    choices.push_back({FolderChoice::PsOne, "PS1 games", {}, now.psOne, now.drive + "/PSP/GAME"});
    for (const Platform& console : consoles) {
        if (zip_endings(console.slug).empty()) continue;  // no retro console, or one that the app can't download for
        choices.push_back({FolderChoice::Console, console.name, console.slug, console_folder(console.slug, console.folder, now),
                           console_folder(console.slug, console.folder, {.retro = {}, .drive = now.drive})});
    }
    return choices;
}

Folders with_folder(Folders folders, const FolderChoice& choice, const std::string& folder) {
    if (choice.what == FolderChoice::Discs) folders.discs = folder;
    if (choice.what == FolderChoice::PsOne) folders.psOne = folder;
    if (choice.what == FolderChoice::Console) folders.retro[choice.slug] = folder;
    return folders;
}

std::vector<std::string> folders_to_choose(Files& files, const FolderChoice& choice, const std::atomic<bool>& stop) {
    std::vector<std::string> found = {choice.usual}, names, inside;
    const bool retro = choice.what == FolderChoice::Console;
    const OnStick kind = choice.what == FolderChoice::Discs ? OnStick::Disc : OnStick::Eboot;
    const std::string root = retro ? choice.usual.substr(0, choice.usual.rfind('/')) : choice.usual;
    files.list(root, names);
    std::ranges::sort(names, {}, [](const std::string& name) { return lower(name); });
    for (const std::string& name : names) {
        if (stop) break;
        const std::string path = root + "/" + name;
        // Only names that place takes as they are.
        if (name.starts_with('.') || clean_name(name) != name || !safe_in_header(name)) continue;
        if (!retro && !can_hold_games(kind, name)) continue;
        if (std::ranges::any_of(found, [&](const std::string& other) { return same_name(other, path); }) || !is_folder(files, path)) continue;
        // A game's own folder isn't one for games.
        if (kind == OnStick::Eboot && !retro && files.list(path, inside) == FileResult::Ok &&
            std::ranges::any_of(inside, [](const std::string& one) { return same_name(one, "EBOOT.PBP"); }))
            continue;
        found.push_back(path);
    }
    if (std::ranges::none_of(found, [&](const std::string& other) { return same_name(other, choice.folder); })) found.push_back(choice.folder);
    return found;
}

bool both_drives(Files& files) {
    return std::ranges::all_of(gameDrives, [&](std::string_view drive) {
        uint64_t bytes = 0;
        return files.free_bytes(std::string(drive), bytes) == FileResult::Ok;
    });
}

// ---- The page after the first pairing

FirstFoldersPage::FirstFoldersPage(std::function<void(Folders)> use) : use_(std::move(use)) {
    page_.title = "Where games go";
    page_.message = looking;
    waiting_ = true;
}

void FirstFoldersPage::fill(const Folders& found) {
    const Folders all = with_usual_folders(found);
    std::vector<Row> rows = {{.text = "PSP games", .detail = folder_text(all.discs), .kind = RowKind::Fact},
                             {.text = "PS1 games", .detail = folder_text(all.psOne), .kind = RowKind::Fact},
                             {.text = "Retro games", .detail = "ROMs / one folder for each console", .kind = RowKind::Fact},
                             {.text = "Use these", .kind = RowKind::Button}};
    std::string message = "These folders were found on the memory stick.";
    if (all.drive == "ef0:") message = "These folders were found in the system storage.";
    found_ = found;
    page_.message = std::move(message);
    set_rows(page_, std::move(rows));
    waiting_ = false;
}

void FirstFoldersPage::fail(std::string) {
    std::string message = std::string(games_drive() == "ef0:" ? "The system storage" : "The memory stick") +
                          " couldn't be looked at. These are the usual folders.";
    fill({.retro = {}, .drive = games_drive()});
    page_.message = std::move(message);
}

OwnPage::Action FirstFoldersPage::press(Key key) {
    if (key != Key::Ok || waiting_) return {};
    return [use = use_, found = found_] { use(found); };
}

// ---- In Settings

FoldersPage::FoldersPage(std::vector<FolderChoice> choices, std::function<void(const FolderChoice&)> choose) : choose_(std::move(choose)) {
    page_.title = "Folders";
    update(std::move(choices));
}

void FoldersPage::update(std::vector<FolderChoice> choices) {
    std::vector<Row> rows;
    for (const FolderChoice& choice : choices)
        rows.push_back({.text = choice.text, .detail = choice.what == FolderChoice::Drive ? drive_text(choice.folder) : folder_text(choice.folder)});
    if (page_.cursor < choices_.size()) {
        const FolderChoice& before = choices_[page_.cursor];
        const auto same = std::ranges::find_if(choices, [&](const FolderChoice& one) { return one.what == before.what && one.slug == before.slug; });
        if (same != choices.end()) page_.cursor = static_cast<size_t>(same - choices.begin());
    }
    set_rows(page_, std::move(rows));
    choices_ = std::move(choices);
}

void FoldersPage::wait() {
    page_.message = looking;
    page_.shown = 6;
    scroll(page_);
    waiting_ = true;
}

OwnPage::Keys FoldersPage::keys() const {
    if (waiting_) return {};
    Keys keys = {{Key::Ok, "Change"}};
    if (page_.rows.size() > page_.shown) keys.emplace_back(Key::Next, "Page");
    return keys;
}

OwnPage::Action FoldersPage::press(Key key) {
    if (key != Key::Ok || waiting_ || page_.cursor >= choices_.size()) return {};
    return [choose = choose_, choice = choices_[page_.cursor]] { choose(choice); };
}

PickFolderPage::PickFolderPage(const FolderChoice& choice, std::vector<std::string> folders, std::function<void(const std::string&)> pick)
    : folders_(std::move(folders)), pick_(std::move(pick)) {
    page_.title = choice.text;
    page_.detail = "Folders";
    std::vector<Row> rows;
    for (const std::string& folder : folders_) {
        const bool now = same_name(folder, choice.folder);
        if (now) page_.cursor = rows.size();
        rows.push_back({.text = folder_text(folder), .tick = now ? Tick::On : Tick::Off});
    }
    set_rows(page_, std::move(rows));
}

OwnPage::Action PickFolderPage::press(Key key) {
    if (key != Key::Ok || page_.cursor >= folders_.size()) return {};
    return [pick = pick_, folder = folders_[page_.cursor]] { pick(folder); };
}

}  // namespace rb
#endif
