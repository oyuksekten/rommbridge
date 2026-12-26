#include "queue_file.hpp"

#include "making_room.hpp"
#include "rb/console.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace rb {
namespace {

constexpr std::string_view firstLine = "RomMBridge queue\t1\n";
constexpr std::array<std::string_view, 4> states = {"waiting", "ready", "paused", "attention"};
constexpr std::array<std::string_view, 3> stages = {"fetching", "placing", "placed"};
// The last one is a zip to unpack, whose size is checked. It has two fields more.
constexpr std::array<std::string_view, 4> checks = {"package", "hash", "size", "zip"};
constexpr size_t zipCheck = 3;
// Of a deletion, as in OnStick.
#ifdef RB_PSP
constexpr std::array<std::string_view, 2> kinds = {"disc", "eboot"};
#else
constexpr std::array<std::string_view, 4> kinds = {"disc", "eboot", "package", "retro"};
#endif
constexpr std::array<std::string_view, 3> progress = {"ticked", "started", "revoked"};

// An item that is being downloaded or checked is waiting again after a restart.
size_t state_index(State state) {
    return state == State::Ready ? 1 : state == State::Paused ? 2 : state == State::NeedsAttention ? 3 : 0;
}
constexpr std::array<State, 4> stateValues = {State::Waiting, State::Ready, State::Paused, State::NeedsAttention};

// Lines of fields with a tab between them. A field never holds a tab or line break itself.
class Writer {
public:
    explicit Writer(std::string& text) : text_(text) {}
    void add(std::string_view value) {
        if (!lineStart_) text_ += '\t';
        lineStart_ = false;
        for (const char c : value) {
            if (c == '\\') text_ += "\\\\";
            else if (c == '\t') text_ += "\\t";
            else if (c == '\n') text_ += "\\n";
            else if (c == '\r') text_ += "\\r";
            else text_ += c;
        }
    }
    void add(uint64_t value) { add(std::string_view(std::to_string(value))); }
    void end_line() {
        text_ += '\n';
        lineStart_ = true;
    }

private:
    std::string& text_;
    bool lineStart_ = true;
};

// After the first problem, ok() is false and everything reads as empty.
class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    void next_line() {
        const size_t end = text_.find('\n');
        ok_ = ok_ && !line_ && end != text_.npos;
        if (!ok_) return;
        line_ = text_.substr(0, end);
        text_.remove_prefix(end + 1);
    }
    std::string text() {
        std::string value;
        if (!ok_ || !line_) {
            ok_ = false;
            return value;
        }
        const auto [field, rest] = split(*line_, '\t');
        line_ = rest;
        value.reserve(field.size());
        for (size_t i = 0; i < field.size(); ++i) {
            if (field[i] != '\\') {
                value += field[i];
                continue;
            }
            const size_t which = ++i < field.size() ? std::string_view("\\tnr").find(field[i]) : std::string_view::npos;
            if (which == std::string_view::npos) {
                ok_ = false;
                return {};
            }
            value += "\\\t\n\r"[which];
        }
        return value;
    }
    template <typename Number>
    Number number() {
        const auto value = rb::number<Number>(text());
        ok_ = ok_ && value;
        return value.value_or(0);
    }
    bool flag() { return choice(std::array<std::string_view, 2>{"0", "1"}) == 1; }
    template <size_t size>
    size_t choice(const std::array<std::string_view, size>& words) {
        const auto found = std::ranges::find(words, text());
        ok_ = ok_ && found != words.end();
        return ok_ ? static_cast<size_t>(found - words.begin()) : 0;
    }
    void require(bool good) { ok_ = ok_ && good; }
    bool ok() const { return ok_; }
    bool line_done() const { return !line_; }
    bool all_done() const { return !line_ && text_.empty(); }

private:
    std::string_view text_;
    std::optional<std::string_view> line_;  // what is left of the line
    bool ok_ = true;
};

bool safe_place(const Place& place) {
    if (place.name.empty() || place.name == "." || place.name == ".." || place.name.find('/') != place.name.npos ||
        !on_a_drive(place.folder) || (is_unpacked(place) && !on_a_drive(place.gameFolder)))
        return false;
    return (place.folder + "/" + place.gameFolder + "/").find("/../") == std::string::npos;
}

void write_file(Writer& rows, const RomFile& file, const Place& place, const Part& part) {
    rows.add("file");
    for (const std::string* field : {&file.name, &file.folder, &file.category, &file.updatedAt, &file.sha1, &file.md5,
                                     &place.folder, &place.name, &part.hash, &part.validator})
        rows.add(*field);
    rows.add(static_cast<uint64_t>(file.id));
    rows.add(file.size);
    rows.add(part.position);
    rows.add(checks[is_unpacked(place) ? zipCheck : static_cast<size_t>(place.check)]);
    rows.add(part.checked ? "1" : "0");
    rows.add(part.hadOld ? "1" : "0");
    if (is_unpacked(place)) {
        rows.add(place.gameFolder);
        rows.add(part.again ? "1" : "0");
    }
    if (part.replaced) rows.add("1");  // a field that the first versions don't know, so only when it is needed
    rows.end_line();
}

// FNV-1a, 64 bits. One changed byte always gives another number.
std::string check_number(std::string_view item, std::string_view files) {
    uint64_t value = 14695981039346656037ull;
    for (const std::string_view text : {item, files})
        for (const char c : text) value = (value ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    return std::to_string(value);
}

std::string pause_line(bool paused) {
    const std::string line = paused ? "paused\t1" : "paused\t0";
    return line + '\t' + check_number(line, {}) + '\n';
}

void write_record(std::string& text, const std::string& line) { text += '\n' + line + '\t' + check_number(line, {}) + '\n'; }

// An empty line, the item's line with its check number at the end, and a line for each file. The empty line is there so
// that a damaged line break joins no two items. What the first versions don't know comes after it in records of its own, with the
// item's id: those versions leave them out and keep the item.
void write_entry(std::string& text, const Entry& entry) {
    std::string line, files;
    Writer out(line), rows(files);
    const Item& item = entry.item;
    const bool placed = entry.stage == Stage::Placed;  // then it is ready, although the player may not see that yet
    out.add("item");
    for (const std::string* field : {&item.id, &item.rom.name, &item.rom.platformSlug, &item.rom.cover,
                                     &item.place.whenReady, &item.origin})
        out.add(*field);
    out.add(placed ? std::string_view() : item.reason);
    out.add(static_cast<uint64_t>(item.rom.id));
    out.add(states[state_index(placed ? State::Ready : item.state)]);
    out.add(stages[static_cast<size_t>(entry.stage)]);
    for (const bool flag : {item.replace, item.sizeOnly, entry.removed, entry.clash}) out.add(flag ? "1" : "0");
    out.add(entry.parts.size());
    if (has_zip(item)) out.add(entry.games.size());
    for (size_t i = 0; i < entry.parts.size(); ++i)
        write_file(rows, item.place.files[i].first, item.place.files[i].second, entry.parts[i]);
    for (size_t i = 0; i < entry.games.size(); ++i)
        write_file(rows, entry.games[i].first, entry.games[i].second, entry.gameParts[i]);
    text += '\n' + line + '\t' + check_number(line, files) + '\n' + files;
    if (placed) return;
    if (entry.top) {
        std::string record;
        Writer top(record);
        top.add("top");
        top.add(item.id);
        write_record(text, record);
    }
    if (canMakeRoom && known_by_names(item)) {
        // The names by which in_download knows the game.
        std::string record;
        Writer game(record);
        game.add("game");
        game.add(item.id);
        game.add(item.rom.fsName);
        for (const auto& [file, place] : item.place.files) game.add(file.discId);
        write_record(text, record);
    }
}

void read_file(Reader& in, std::vector<std::pair<RomFile, Place>>& files, std::vector<Part>& parts) {
    in.next_line();
    in.require(in.text() == "file");
    auto& [file, place] = files.emplace_back();
    Part& part = parts.emplace_back();
    file.missing = false;
    for (std::string* text : {&file.name, &file.folder, &file.category, &file.updatedAt, &file.sha1, &file.md5,
                              &place.folder, &place.name, &part.hash, &part.validator})
        *text = in.text();
    file.id = in.number<int>();
    file.size = in.number<uint64_t>();
    part.position = in.number<uint64_t>();
    const size_t check = in.choice(checks);
    place.check = check == zipCheck ? Check::SizeOnly : static_cast<Check>(check);
    part.checked = in.flag();
    part.hadOld = in.flag();
    if (check == zipCheck) {
        place.gameFolder = in.text();
        part.again = in.flag();
        in.require(is_unpacked(place));
    }
    if (in.ok() && !in.line_done()) in.require(part.replaced = in.flag());
    in.require(in.line_done() && part.position <= file.size &&
               (!part.checked || part.position == file.size));
}

bool usable_games(const Entry& entry) {
    for (size_t i = 0; i < entry.games.size(); ++i) {
        const Place& place = entry.games[i].second;
        if (!safe_place(place)) return false;
        for (size_t other = 0; other < i; ++other)
            if (entry.games[other].second.name == place.name && entry.games[other].second.folder == place.folder) return false;
    }
    return true;
}

void read_entry(Reader& in, Entry& entry) {
    Item& item = entry.item;
    for (std::string* text : {&item.id, &item.rom.name, &item.rom.platformSlug, &item.rom.cover, &item.place.whenReady,
                              &item.origin, &item.reason})
        *text = in.text();
    item.rom.id = in.number<int>();
    item.state = stateValues[in.choice(states)];
    entry.stage = static_cast<Stage>(in.choice(stages));
    for (bool* flag : {&item.replace, &item.sizeOnly, &entry.removed, &entry.clash}) *flag = in.flag();
    const size_t files = in.number<size_t>();
    const bool more = in.ok() && !in.line_done();  // only with a zip to unpack, or at the top
    const size_t games = more ? in.number<size_t>() : 0;
    if (in.ok() && !in.line_done()) {  // for a while it was here
        entry.top = in.flag();
        in.require(entry.top);
    }
    in.require(in.line_done() && (item.state == State::Ready) == (entry.stage == Stage::Placed));
    for (size_t i = 0; i < files && in.ok(); ++i) read_file(in, item.place.files, entry.parts);
    for (size_t i = 0; i < games && in.ok(); ++i) read_file(in, entry.games, entry.gameParts);
    in.require(more == (has_zip(item) || entry.top) && (games == 0 || has_zip(item)) && usable(item) && usable_games(entry));
    if (entry.stage == Stage::Fetching) return;
    in.require(!has_zip(item) || games > 0);
    in.require(std::ranges::all_of(entry.gameParts, &Part::checked));
    for (size_t i = 0; i < entry.parts.size(); ++i)
        in.require(entry.parts[i].checked || (entry.stage == Stage::Placed && is_unpacked(item.place.files[i].second)));
}

// What belongs to the item before it. False when it is damaged.
bool read_top(Reader& in, Entry& entry) {
    in.require(in.text() == entry.item.id && in.all_done());
    entry.top = entry.top || in.ok();
    return in.ok();
}
bool read_game(Reader& in, Entry& entry) {
    Item& item = entry.item;
    in.require(in.text() == item.id);
    std::string name = in.text();
    std::vector<std::string> ids;
    for (size_t i = 0; i < item.place.files.size(); ++i) ids.push_back(in.text());
    if (!in.ok() || !in.all_done()) return false;
    item.rom.fsName = std::move(name);
    for (size_t i = 0; i < ids.size(); ++i) item.place.files[i].first.discId = std::move(ids[i]);
    return true;
}

// Written like an item without files.
void write_deletion(std::string& text, const Deletion& deletion) {
    std::string line;
    Writer out(line);
    out.add("delete");
    out.add(kinds[static_cast<size_t>(deletion.kind)]);
    for (const std::string* field : {&deletion.path, &deletion.key.id, &deletion.key.stem, &deletion.title}) out.add(*field);
    out.add(deletion.bytes);
    out.add(progress[deletion.revoked ? 2 : deletion.started ? 1 : 0]);
    if (deletion.kind == OnStick::Package) out.add(deletion.served ? "1" : "0");
    write_record(text, line);
}

// False when it is damaged, or when no game that may be deleted can be at its path.
bool read_deletion(Reader& in, std::vector<Deletion>& deletions) {
    Deletion deletion{static_cast<OnStick>(in.choice(kinds)), {}, 0};
    for (std::string* text : {&deletion.path, &deletion.key.id, &deletion.key.stem, &deletion.title}) *text = in.text();
    deletion.bytes = in.number<uint64_t>();
    const size_t at = in.choice(progress);
    deletion.started = at > 0;
    deletion.revoked = at == 2;
    if (deletion.kind == OnStick::Package) deletion.served = in.flag();
    if (!in.ok() || !in.all_done() || !may_be_deleted(deletion.kind, deletion.path)) return false;
    deletions.push_back(std::move(deletion));
    return true;
}

// The first line and all lines after it that belong to files.
size_t record_size(std::string_view text) {
    size_t at = 0;
    do {
        const size_t end = text.find('\n', at);
        if (end == text.npos) return text.size();
        at = end + 1;
    } while (text.substr(at).starts_with("file\t"));
    return at;
}

// The record without its check number, or nothing when that is wrong.
std::string checked(std::string_view record) {
    const size_t end = std::min(record.find('\n'), record.size());
    const size_t at = record.substr(0, end).rfind('\t');
    if (at == record.npos || end == record.size()) return {};
    const std::string_view line = record.substr(0, at), files = record.substr(end + 1);
    if (record.substr(at + 1, end - at - 1) != check_number(line, files)) return {};
    return std::string(line) + '\n' + std::string(files);
}

}  // namespace

bool usable(const Item& item) {
    if (item.id.empty() || item.rom.id < 0) return false;
    const auto& files = item.place.files;
    for (size_t i = 0; i < files.size(); ++i) {
        const auto& [file, place] = files[i];
        if (file.id < 0 || !safe_place(place)) return false;
        for (size_t other = 0; other < i; ++other)
            if (same_file(files[other].second, place)) return false;
    }
    return true;
}

std::string to_text(const Entries& entries, bool allPaused, const std::vector<Deletion>& deletions) {
    std::string text(firstLine);
    text += pause_line(allPaused);
    for (const auto& entry : entries) write_entry(text, *entry);
    for (const Deletion& deletion : deletions) write_deletion(text, deletion);
    return text + "end\n";  // shows that nothing was cut off
}

Loaded from_text(std::string_view text, Entries& entries, bool& allPaused, [[maybe_unused]] std::vector<Deletion>* deletions) {
    entries.clear();
    if (deletions) deletions->clear();
    allPaused = false;
    if (!text.starts_with(firstLine)) return Loaded::None;
    text.remove_prefix(firstLine.size());
    if (text.empty()) return Loaded::None;
    const std::string_view second = text.substr(0, std::min(text.find('\n'), text.size() - 1) + 1);
    text.remove_prefix(second.size());
    // When it can't be known, nothing starts by itself.
    allPaused = second != pause_line(false);
    bool lost = allPaused && second != pause_line(true);
    [[maybe_unused]] bool itemLost = false;  // or what was perhaps an item

    // The item before, unless it was left out. Another record that is damaged costs only itself.
    Entry* latest = nullptr;
    while (text != "end\n") {
        if (text.empty()) {
            itemLost = lost = true;
            break;
        }
        if (text.starts_with('\n')) {
            text.remove_prefix(1);
            continue;
        }
        const size_t size = record_size(text);
        const std::string record = checked(text.substr(0, size));
        const bool isItem = text.starts_with("item\t");
        const bool other = text.starts_with("top\t") || text.starts_with("game\t") || text.starts_with("delete\t");
        text.remove_prefix(size);
        if (record.empty() && !isItem) {
            lost = true;
            itemLost = itemLost || !other;
            continue;
        }
        Reader in(record);
        in.next_line();
        const std::string what = in.text();
        if (what == "top" || (canMakeRoom && what == "game")) {
            lost = !latest || !(what == "top" ? read_top(in, *latest) : read_game(in, *latest)) || lost;
            continue;
        }
        if constexpr (canMakeRoom) {
            if (what == "delete") {
                std::vector<Deletion> unused;
                lost = !read_deletion(in, deletions ? *deletions : unused) || lost;
                continue;
            }
        }
        in.require(what == "item");
        auto entry = std::make_unique<Entry>();
        read_entry(in, *entry);
        in.require(in.all_done() && (entry->removed || std::ranges::none_of(entries, [&](const auto& other) {
                                         return !other->removed && other->item.id == entry->item.id;
                                     })));
        latest = in.ok() ? entry.get() : nullptr;
        if (!in.ok()) {
            itemLost = lost = true;
            continue;
        }
        entries.push_back(std::move(entry));
    }
#ifndef RB_PSP
    // Nobody knows which files a lost download needs, so nothing stays ticked. What has already started to go is only recorded.
    if (itemLost && deletions) {
        std::erase_if(*deletions, [](const Deletion& one) { return !one.started; });
        for (Deletion& one : *deletions) one.revoked = true;
    }
#endif
    return lost ? Loaded::SomeLost : Loaded::All;
}

}  // namespace rb
