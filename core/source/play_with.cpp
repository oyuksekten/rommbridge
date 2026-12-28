#include "play_with.hpp"

#include "app_text.hpp"
#include "packing.hpp"
#include "place_names.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

// The file can be longer than all that may be chosen: the keys of games change, and it has the consoles too.
constexpr size_t largestFileOfChoices = 512 << 10, mostBytesOfGames = 100 << 10;
constexpr std::string_view withoutSum = "play with 1", firstLine = "play with 2", sumStart = "sum\t";
constexpr char canTurnOff[] = "Can turn the PSP off";
#ifdef RB_PSP
constexpr char askEachTime[] = "Ask each time";
#endif

std::string path_of_file() { return std::string(data_folder()) + "/play-with.txt"; }

Row row_of(const Program& program) { return {.text = program.name, .detail = program.risky ? canTurnOff : ""}; }

size_t bytes_of(const PlayChoices::OfGame& one) { return one.game.size() + one.id.size() + one.name.size() + one.slug.size() + 4; }

// The settings in the file, without its first line and its sum. Empty when it isn't whole.
std::string_view settings_in(std::string_view file, bool& hasSum) {
    const auto [first, lines] = split(file, '\n');
    hasSum = first == firstLine;
    if (first == withoutSum && !file.contains("\nsum\t")) return lines.value_or("");  // with a sum it is a damaged newer one
    const size_t last = file.size() < 2 ? file.npos : file.rfind('\n', file.size() - 2);
    if (!hasSum || last == file.npos) return {};
    const std::string_view before = file.substr(0, last + 1);
    std::string_view sum = file.substr(last + 1);
    if (!sum.starts_with(sumStart) || !sum.ends_with('\n')) return {};
    sum = sum.substr(sumStart.size(), sum.size() - sumStart.size() - 1);
    return sum == std::to_string(sum_of(before)) ? before.substr(first.size() + 1) : std::string_view();
}

// Whether there is room for this one, in place of the one that its game has.
bool fits(const std::vector<PlayChoices::OfGame>& games, const PlayChoices::OfGame& one) {
    size_t count = 1, bytes = bytes_of(one);
    for (const PlayChoices::OfGame& other : games) {
        if (other.game == one.game || other.id.empty()) continue;
        ++count;
        bytes += bytes_of(other);
    }
    return count <= PlayChoices::mostGames && bytes <= mostBytesOfGames;
}

const Program* find(const std::vector<Program>& programs, const std::string& id) {
    const auto found = std::ranges::find(programs, id, &Program::id);
    return found == programs.end() ? nullptr : &*found;
}

}  // namespace

// ---- The settings

std::string PlayChoices::of(const std::string& slug) const {
    const auto found = chosen_.find(slug);
    return found == chosen_.end() ? "" : found->second;
}
void PlayChoices::choose(const std::string& slug, std::string id) {
    chosen_[slug] = std::move(id);
    unsaved_.change();
}
std::vector<std::string> PlayChoices::consoles() const {
    std::vector<std::string> slugs;
    for (const auto& [slug, id] : chosen_)
        if (!id.empty()) slugs.push_back(slug);
    return slugs;
}

const PlayChoices::OfGame* PlayChoices::of_game(std::string_view game, std::string_view slug) const {
    const auto found = std::ranges::find(games_, game, &OfGame::game);
    if (found == games_.end() || found->id.empty()) return nullptr;
    return !slug.empty() && !found->slug.empty() && slug != found->slug ? nullptr : &*found;
}
std::string PlayChoices::choose_for_game(OfGame one) {
    const bool leaves = one.id.empty();
    if (leaves && known_ && !of_game(one.game)) return {};
    if (!leaves && !fits(games_, one)) return noRoomForChoices;
    games_.reserve(games_.size() + 1);  // nothing throws after the old one is gone
    std::erase_if(games_, [&](const OfGame& other) { return other.game == one.game; });
    if (!leaves || !known_) games_.push_back(std::move(one));
    unsaved_.change();
    return {};
}
void PlayChoices::join(std::string_view from, const std::string& to, const std::string& slug) {
    if (!of_game(from, slug) || from == to) return;
    std::string game = to, console = slug;  // nothing throws after this
    const bool stays = of_game(to, slug);
    std::erase_if(games_, [&](const OfGame& one) { return one.game == (stays ? from : std::string_view(to)); });
    if (!stays) {
        OfGame& one = *std::ranges::find(games_, from, &OfGame::game);
        one.game = std::move(game);
        one.slug = std::move(console);
    }
    unsaved_.change();
}

bool PlayChoices::take(std::string_view file) {
    std::vector<OfGame> games;
    std::map<std::string, std::string> all;
    bool hasSum = false;
    std::optional<std::string_view> rest = settings_in(file, hasSum);
    while (rest) {
        const auto [line, others] = split(*rest, '\n');
        const auto [slug, set] = split(line, '\t');
        const auto [id, more] = split(set.value_or(""), '\t');
        const auto [name, console] = hasSum ? split(more.value_or(""), '\t') : std::pair(more.value_or(""), std::optional<std::string_view>());
        // Without the end of its line it can be cut off. The key of a game has a colon.
        if (others && is_program_id(id)) {
            if (!more && needs_program(slug)) all[std::string(slug)] = id;
            const bool isNew = !std::ranges::contains(games, slug, &OfGame::game);
            if (isNew && !name.empty() && slug.contains(':') && safe_in_header(slug) && safe_in_header(name))
                games.push_back({std::string(slug), std::string(id), std::string(name), std::string(console.value_or(""))});
        }
        rest = others;
    }
    for (const auto& [slug, id] : chosen_) all[slug] = id;
    bool whole = true;
    for (const OfGame& one : games_) {
        const bool leaves = one.id.empty();
        if (!leaves && !fits(games, one)) {
            whole = false;
            continue;
        }
        std::erase_if(games, [&](const OfGame& other) { return other.game == one.game; });
        if (!leaves) games.push_back(one);
    }
    chosen_ = std::move(all);
    games_ = std::move(games);
    known_ = true;
    return whole;
}

// ---- The file: a line for each setting, and the sum of them all.

std::optional<std::string> PlayChoices::to_write() const {
    if (!known_ || !changed()) return {};
    std::string text = std::string(firstLine) + "\n";
    for (const auto& [slug, id] : chosen_)
        if (!id.empty()) text += slug + '\t' + id + '\n';
    for (const OfGame& one : games_) text += one.game + '\t' + one.id + '\t' + one.name + '\t' + one.slug + '\n';
    const uint32_t sum = sum_of(text);
    text += std::string(sumStart) + std::to_string(sum) + '\n';
    if (text.size() > largestFileOfChoices) return {};  // it couldn't be read again
    return text;
}

std::optional<std::string> read_play_choices(Files& files) {
    uint64_t size = 0;
    if (files.size(path_of_file(), size) == FileResult::Failed) return {};
    if (size > largestFileOfChoices) return "";
    std::string text(static_cast<size_t>(size), '\0');
    size_t got = 0;
    if (!text.empty() && files.read(path_of_file(), 0, text.data(), text.size(), got) == FileResult::Failed) return {};
    if (got != text.size()) return {};  // only a part of it: not what the file says
    return text;
}
bool write_play_choices(Files& files, const std::string& text) { return files.write_atomic(path_of_file(), text); }

// ---- The page before a game starts

PlayWithPage::PlayWithPage(const std::string& game, Programs found, const std::string& set, std::function<void(const Program&, For)> use)
    : programs_(std::move(found.programs)), use_(std::move(use)) {
    page_.title = game;
    page_.detail = "Play with";
    if (const Program* const other = find(found.others, set)) page_.message = other->name + " can't open this file.";
    else if (!found.gone.empty()) page_.message = found.gone + " isn't there now.";
    if (!page_.message.empty()) page_.shown = 6;
    std::vector<Row> rows;
    for (const Program& program : programs_) rows.push_back(row_of(program));
    set_rows(page_, std::move(rows));
}

OwnPage::Action PlayWithPage::press(Key key) {
    if (!std::ranges::contains(keys(), key, &Keys::value_type::first) || page_.cursor >= programs_.size()) return {};
    const For what = key == Key::Ok ? For::Once : key == Key::Select ? For::Console : For::Game;
    return [use = use_, program = programs_[page_.cursor], what] { use(program, what); };
}

#ifdef RB_PSP
// ---- Settings

PlaySettingsPage::PlaySettingsPage(std::string_view drive, std::function<void(const PlayConsole&)> choose) : choose_(std::move(choose)) {
    page_.title = "Play with";
    page_.detail = "Settings";
    page_.message = about_drive("Looking at the memory stick", drive);
    waiting_ = true;
}

void PlaySettingsPage::fill(std::vector<PlayConsole> consoles, bool homeLoaded) {
    consoles_ = std::move(consoles);
    homeLoaded_ = homeLoaded;
    list();
    waiting_ = false;
}
void PlaySettingsPage::set(const std::string& slug, const std::string& id) {
    for (PlayConsole& console : consoles_)
        if (console.slug == slug) console.set = id;
    list();
}

void PlaySettingsPage::list() {
    std::erase_if(consoles_, [](const PlayConsole& console) {
        return console.set.empty() && console.programs.size() < 2 && std::ranges::none_of(console.programs, &Program::risky);
    });
    std::vector<Row> rows;
    for (const PlayConsole& console : consoles_) {
        const Program* const program = find(console.programs, console.set);
        rows.push_back({.text = console.name,
                        .detail = console.set.empty() ? askEachTime : program ? program->name : console.gone + ", isn't there"});
    }
    page_.shown = 6;  // below the message
    page_.message = !rows.empty() ? "The program that Play starts a console's games with."
                    : homeLoaded_ ? "No console has more than one program to choose from."
                                  : noConsolesYet;
    set_rows(page_, std::move(rows));
}

OwnPage::Action PlaySettingsPage::press(Key key) {
    if (key != Key::Ok || page_.cursor >= consoles_.size()) return {};
    return [choose = choose_, console = consoles_[page_.cursor]] { choose(console); };
}

PickProgramPage::PickProgramPage(const PlayConsole& console, std::function<void(const std::string&)> pick) : ids_({""}), pick_(std::move(pick)) {
    page_.title = console.name;
    page_.detail = "Play with";
    std::vector<Row> rows = {{askEachTime}};
    for (const Program& program : console.programs) {
        rows.push_back(row_of(program));
        ids_.push_back(program.id);
    }
    if (!console.set.empty() && !find(console.programs, console.set)) {
        page_.message = console.gone + " isn't there now.";
        page_.shown = 6;
    }
    set_rows(page_, std::move(rows));
    const auto now = std::ranges::find(ids_, console.set);
    page_.cursor = now == ids_.end() ? 0 : static_cast<size_t>(now - ids_.begin());
    scroll(page_);
}

OwnPage::Action PickProgramPage::press(Key key) {
    if (key != Key::Ok || page_.cursor >= ids_.size()) return {};
    return [pick = pick_, id = ids_[page_.cursor]] { pick(id); };
}
#endif

}  // namespace rb
