#include "play_with.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t largestFileOfChoices = 16 << 10;
constexpr std::string_view firstLine = "play with 1";
constexpr char canTurnOff[] = "Can turn the PSP off";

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

void PlayChoices::take(std::string_view file) {
    std::map<std::string, std::string> all;
    const auto [first, lines] = split(file, '\n');
    std::optional<std::string_view> rest = first == firstLine ? lines : std::nullopt;
    while (rest) {
        const auto [line, others] = split(*rest, '\n');
        const auto [slug, id] = split(line, '\t');
        // Without the end of its line it can be cut off.
        if (others && id && needs_program(slug) && is_program_id(*id)) all[std::string(slug)] = *id;
        rest = others;
    }
    for (const auto& [slug, id] : chosen_) all[slug] = id;
    chosen_ = std::move(all);
    known_ = true;
}
std::optional<std::string> PlayChoices::to_write() {
    if (!known_ || !toWrite_) return {};
    std::string text = std::string(firstLine) + "\n";
    for (const auto& [slug, id] : chosen_)
        if (!id.empty()) text += slug + '\t' + id + '\n';
    toWrite_ = false;
    return text;
}

std::optional<std::string> read_play_choices(Files& files) {
    std::string text(largestFileOfChoices, '\0');
    size_t got = 0;
    if (files.read(path_of_file(), 0, text.data(), text.size(), got) == FileResult::Failed) return {};
    text.resize(got);
    return text;
}
bool write_play_choices(Files& files, const std::string& text) { return files.write_atomic(path_of_file(), text); }

// ---- The page before a game starts

PlayWithPage::PlayWithPage(const std::string& game, Programs found, const std::string& set, std::function<void(const Program&, bool)> use)
    : programs_(std::move(found.programs)), use_(std::move(use)) {
    page_.title = game;
    page_.detail = "Play with";
    if (const Program* const other = find(found.others, set)) page_.message = other->name + " can't open this file.";
    else if (!set.empty()) page_.message = program_name(set) + " isn't there now.";
    if (!page_.message.empty()) page_.shown = 6;
    std::vector<Row> rows;
    for (const Program& program : programs_) rows.push_back(row_of(program));
    set_rows(page_, std::move(rows));
}

OwnPage::Action PlayWithPage::press(Key key) {
    if ((key != Key::Ok && key != Key::Select) || page_.cursor >= programs_.size()) return {};
    return [use = use_, program = programs_[page_.cursor], always = key == Key::Select] { use(program, always); };
}

}  // namespace rb
#endif
