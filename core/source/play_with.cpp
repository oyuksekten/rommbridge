#include "play_with.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "place_names.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t largestFileOfChoices = 128 << 10, mostBytesOfGames = 100 << 10;
constexpr std::string_view firstLine = "play with 1";
constexpr char askEachTime[] = "Ask each time", canTurnOff[] = "Can turn the PSP off";

std::string path_of_file() { return data_folder() + "/play-with.txt"; }

Row row_of(const Program& program) { return {.text = program.name, .detail = program.risky ? canTurnOff : ""}; }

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
    toWrite_ = true;
}
std::vector<std::string> PlayChoices::consoles() const {
    std::vector<std::string> slugs;
    for (const auto& [slug, id] : chosen_)
        if (!id.empty()) slugs.push_back(slug);
    return slugs;
}

const PlayChoices::OfGame* PlayChoices::of_game(std::string_view game) const {
    const auto found = std::ranges::find(games_, game, &OfGame::game);
    return found == games_.end() || found->id.empty() ? nullptr : &*found;
}
void PlayChoices::choose_for_game(OfGame one) {
    const bool leaves = one.id.empty();
    if (leaves && known_ && !of_game(one.game)) return;
    games_.reserve(games_.size() + 1);  // nothing throws after the old one is gone
    std::erase_if(games_, [&](const OfGame& other) { return other.game == one.game; });
    if (!leaves || !known_) games_.push_back(std::move(one));
    keep_newest();
    toWrite_ = true;
}
void PlayChoices::join(std::string_view from, const std::string& to) {
    const OfGame* const own = of_game(from);
    if (!own || from == to) return;
    OfGame one = *own;
    choose_for_game({.game = one.game});
    one.game = to;
    if (!of_game(to)) choose_for_game(std::move(one));
}
void PlayChoices::keep_newest() {
    size_t bytes = 0, first = games_.size();
    while (first > 0 && games_.size() - first < mostGames) {
        const OfGame& one = games_[first - 1];
        bytes += one.game.size() + one.id.size() + one.name.size() + 3;
        if (bytes > mostBytesOfGames) break;
        --first;
    }
    games_.erase(games_.begin(), games_.begin() + static_cast<std::ptrdiff_t>(first));
}

void PlayChoices::take(std::string_view file) {
    std::vector<OfGame> games;
    std::map<std::string, std::string> all;
    const auto [first, lines] = split(file, '\n');
    std::optional<std::string_view> rest = first == firstLine ? lines : std::nullopt;
    while (rest) {
        const auto [line, others] = split(*rest, '\n');
        const auto [slug, set] = split(line, '\t');
        const auto [id, name] = split(set.value_or(""), '\t');
        // Without the end of its line it can be cut off. The key of a game has a colon.
        if (others && is_program_id(id)) {
            if (!name && needs_program(slug)) all[std::string(slug)] = id;
            if (name && !name->empty() && slug.contains(':') && safe_in_header(slug) && safe_in_header(*name) &&
                !std::ranges::contains(games, slug, &OfGame::game))
                games.push_back({std::string(slug), std::string(id), std::string(*name)});
        }
        rest = others;
    }
    for (const auto& [slug, id] : chosen_) all[slug] = id;
    std::erase_if(games, [&](const OfGame& one) { return std::ranges::contains(games_, one.game, &OfGame::game); });
    for (const OfGame& one : games_)
        if (!one.id.empty()) games.push_back(one);
    chosen_ = std::move(all);
    games_ = std::move(games);
    known_ = true;
    keep_newest();
}
std::optional<std::string> PlayChoices::to_write() {
    if (!known_ || !toWrite_) return {};
    std::string text = std::string(firstLine) + "\n";
    for (const auto& [slug, id] : chosen_)
        if (!id.empty()) text += slug + '\t' + id + '\n';
    for (const OfGame& one : games_) text += one.game + '\t' + one.id + '\t' + one.name + '\n';
    toWrite_ = false;
    return text;
}

std::optional<std::string> read_play_choices(Files& files) {
    uint64_t size = 0;
    if (files.size(path_of_file(), size) == FileResult::Failed) return {};
    std::string text(static_cast<size_t>(std::min<uint64_t>(size, largestFileOfChoices)), '\0');
    size_t got = 0;
    if (!text.empty() && files.read(path_of_file(), 0, text.data(), text.size(), got) == FileResult::Failed) return {};
    text.resize(got);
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
    if ((key != Key::Ok && key != Key::Select && key != Key::Search) || page_.cursor >= programs_.size()) return {};
    const For what = key == Key::Ok ? For::Once : key == Key::Select ? For::Console : For::Game;
    return [use = use_, program = programs_[page_.cursor], what] { use(program, what); };
}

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

}  // namespace rb
#endif
