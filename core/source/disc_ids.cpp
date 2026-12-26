#include "disc_ids.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "rb/identity.hpp"
#include "rb/sha1.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t mostBytes = 256 << 10;  // more than `most` lines take. Of a longer file only the end is read

std::string line_of(const DiscId& one) {
    return one.server + '\t' + std::to_string(one.rom) + '\t' + std::to_string(one.file) + '\t' + std::to_string(one.bytes) + '\t' + one.id + '\n';
}
std::optional<DiscId> from_line(std::string_view line) {
    std::string_view fields[5];
    for (std::string_view& field : fields) {
        const auto [first, rest] = split(line, '\t');
        field = first;
        line = rest.value_or("");
    }
    const auto rom = number<int>(fields[1]), file = number<int>(fields[2]);
    const auto bytes = number<uint64_t>(fields[3]);
    if (fields[0].empty() || !rom || !file || !bytes || !is_disc_id(fields[4])) return {};
    return DiscId{std::string(fields[0]), *rom, *file, *bytes, std::string(fields[4])};
}

bool same_file(const DiscId& a, const DiscId& b) { return a.server == b.server && a.rom == b.rom && a.file == b.file; }

}  // namespace

std::string server_mark(const std::string& origin) {
    Sha1 hash;
    hash.add(origin.data(), origin.size());
    return hex(hash.done().data(), 8);
}

std::vector<DiscId> disc_ids_of(const Item& item) {
    std::vector<DiscId> found;
    for (const auto& [file, to] : item.place.files) {
        const std::string_view own = std::string_view(to.folder).substr(to.folder.rfind('/') + 1);
        if (same_name(to.name, "EBOOT.PBP") && is_disc_id(own))
            found.push_back({server_mark(item.origin), item.rom.id, file.id, file.size, std::string(own)});
    }
    return found;
}

void DiscIds::read() {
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
        if (from > 0) text.erase(0, std::min(text.find('\n'), text.size() - 1) + 1);  // the line that was cut
    }
    std::vector<DiscId> all;
    for (std::string_view rest = text; !rest.empty();) {
        const std::string_view line = rest.substr(0, rest.find('\n'));
        rest.remove_prefix(std::min(line.size() + 1, rest.size()));
        if (std::optional<DiscId> one = from_line(line)) all.push_back(std::move(*one));
    }
    // What was learned while the file couldn't be read is newer.
    std::erase_if(all, [&](const DiscId& old) { return std::ranges::any_of(all_, [&](const DiscId& one) { return same_file(one, old); }); });
    all.insert(all.end(), all_.begin(), all_.end());
    all_ = std::move(all);
    read_ = true;
}

void DiscIds::learn(const DiscId& one) {
    read();
    if (std::ranges::contains(all_, one)) return;
    std::vector<DiscId> all;
    std::ranges::copy_if(all_, std::back_inserter(all), [&](const DiscId& old) { return !same_file(old, one); });
    all.push_back(one);
    if (all.size() > most) all.erase(all.begin(), all.end() - most);
    all_ = std::move(all);
    changed_ = true;
}

void DiscIds::save() {
    if (!changed_) return;
    read();
    if (!read_) return;
    std::string text;
    for (const DiscId& one : all_) text += line_of(one);
    changed_ = !files_.write_atomic(path_, text);
}

void DiscIds::tell(const std::string& origin, Rom& rom) {
    const auto unknown = [](const RomFile& file) { return file.discId.empty() && lower(ending_of(file.name)) == "pbp"; };
    if (std::ranges::none_of(rom.files, unknown)) return;
    read();
    if (all_.empty()) return;
    const std::string server = server_mark(origin);
    for (RomFile& file : rom.files) {
        if (!unknown(file)) continue;
        // RomM gives a file another number when it has looked through its library again.
        const DiscId* same = nullptr;
        bool several = false;
        for (const DiscId& one : all_) {
            if (one.server != server || one.rom != rom.id || one.bytes != file.size) continue;
            if (one.file == file.id) {
                same = &one;
                several = false;
                break;
            }
            several = several || (same && same->id != one.id);
            same = &one;
        }
        if (same && !several) file.discId = same->id;
    }
}

}  // namespace rb
#endif
