#include "placed_files.hpp"

#ifdef RB_PSP
#include "disc_ids.hpp"
#include "place_names.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t mostBytes = 1 << 20;  // more than `most` lines take, but for very long names. Of a longer file only the end is read

}  // namespace

// Each line has a check number of its own: with a wrong path or id another file would seem to be the game.
std::string PlacedFiles::line_of(const One& one) {
    const std::string text = one.server + '\t' + std::to_string(one.rom) + '\t' + std::to_string(one.bytes) + '\t' + one.path;
    return server_mark(text) + '\t' + text + '\n';
}
bool PlacedFiles::from_line(std::string_view line, One& one) {
    const auto [check, text] = split(line, '\t');
    if (!text || check != server_mark(std::string(*text))) return false;
    const auto [server, afterServer] = split(*text, '\t');
    const auto [rom, afterRom] = split(afterServer.value_or(""), '\t');
    const auto [bytes, path] = split(afterRom.value_or(""), '\t');
    const auto id = number<int>(rom);
    const auto size = number<uint64_t>(bytes);
    if (!id || !size || !path || path->empty()) return false;
    one = {std::string(server), *id, *size, std::string(*path)};
    return true;
}

void PlacedFiles::read() {
    if (read_) return;
    uint64_t size = 0;
    const FileResult result = files_.size(path_, size);
    if (result == FileResult::Failed) return;
    std::string text;
    if (result == FileResult::Ok && size > 0) {
        const uint64_t from = size - std::min(size, mostBytes);
        text.resize(static_cast<size_t>(size - from));
        size_t got = 0;
        if (files_.read(path_, from, text.data(), text.size(), got) != FileResult::Ok) return;
        text.resize(got);
    }
    std::vector<One> all;
    for (std::string_view rest = text; !rest.empty();) {
        const std::string_view line = rest.substr(0, rest.find('\n'));
        rest.remove_prefix(std::min(line.size() + 1, rest.size()));
        if (One one; from_line(line, one)) all.push_back(std::move(one));
    }
    // What was learned while the file couldn't be read is newer.
    std::erase_if(all, [&](const One& old) {
        return std::ranges::any_of(all_, [&](const One& one) { return same_name(one.path, old.path); }) ||
               std::ranges::any_of(gone_, [&](const std::string& path) { return same_name(path, old.path); });
    });
    all.insert(all.end(), std::make_move_iterator(all_.begin()), std::make_move_iterator(all_.end()));
    all_ = std::move(all);
    gone_.clear();
    read_ = true;
}

void PlacedFiles::learn(const PlacedFile& file) {
    if (!safe_in_header(file.path)) return;  // a line can't have it
    read();
    One one{server_mark(file.origin), file.rom, file.bytes, file.path};
    if (std::ranges::contains(all_, one)) return;
    std::vector<One> all;
    all.reserve(all_.size() + 1);
    std::ranges::copy_if(all_, std::back_inserter(all), [&](const One& old) { return !same_name(old.path, one.path); });
    all.push_back(std::move(one));
    if (all.size() > most) all.erase(all.begin(), all.end() - most);
    all_ = std::move(all);
    changed_ = true;
}

void PlacedFiles::forget(std::string_view path) {
    read();
    if (!read_) gone_.emplace_back(path);
    if (std::erase_if(all_, [&](const One& one) { return same_name(one.path, path); }) > 0 || !read_) changed_ = true;
}

void PlacedFiles::save() {
    if (!changed_) return;
    read();
    if (!read_) return;
    std::string text;
    for (const One& one : all_) text += line_of(one);
    changed_ = !files_.write_atomic(path_, text);
}

bool PlacedFiles::has(const PlacedFile& file) {
    read();
    const std::string server = server_mark(file.origin);
    return std::ranges::any_of(all_, [&](const One& one) {
        return one.rom == file.rom && one.bytes == file.bytes && same_name(one.path, file.path) && one.server == server;
    });
}

}  // namespace rb
#endif
