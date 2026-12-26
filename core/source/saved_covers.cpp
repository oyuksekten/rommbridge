#include "saved_covers.hpp"

#ifdef RB_PSP
#include "rb/sha1.hpp"
#include "text.hpp"

#include <algorithm>
#include <mutex>
#include <utility>

namespace rb {
namespace {

uint64_t hash_of(std::string_view text) {
    Sha1 hash;
    hash.add(text.data(), text.size());
    const auto bytes = hash.done();
    uint64_t value = 0;
    for (size_t i = 8; i-- > 0;) value = value << 8 | bytes[i];
    return value;
}

}  // namespace

CoverName cover_name(std::string path) {
    constexpr std::string_view before = "/roms/";
    const std::string_view all = std::string_view(path).substr(0, path.find('?'));
    std::string console;
    if (const size_t at = all.find(before); at != all.npos)
        if (const auto [name, rest] = split(all.substr(at + before.size()), '/'); rest) console = name;
    if (console.empty()) console = "other";
    return {std::move(console), std::move(path)};
}

// From the hash of the path without its "?ts=", and of that.
Parts::Key SavedCovers::key_of(const std::string& path) {
    const std::string_view all = path;
    const size_t end = std::min(all.find('?'), all.size());
    const auto version = static_cast<uint32_t>(hash_of(all.substr(end)));
    return {hash_of(all.substr(0, end)), version == Parts::damaged ? 1 : version};
}

bool SavedCovers::read_on(const std::string& origin, const std::string& console) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.read_on(origin, console);
}
size_t SavedCovers::saved(const std::string& origin, const std::string& console) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.saved(origin, console);
}
SavedCovers::Known SavedCovers::look(const std::string& origin, const CoverName& name) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.look(origin, name.console, key_of(name.path));
}
SavedCovers::Known SavedCovers::last_known(const std::string& origin, const CoverName& name) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.last_known(origin, name.console, key_of(name.path));
}
SavedCovers::Read SavedCovers::read(const std::string& origin, const CoverName& name, std::string& picture) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.read(origin, name.console, key_of(name.path), picture);
}
SavedCovers::Read SavedCovers::read_near(const std::string& origin, const CoverName& name, std::string& picture, const std::vector<std::string>& others,
                                         std::vector<std::optional<std::string>>& more) {
    std::vector<Parts::Key> keys;
    for (const std::string& path : others) keys.push_back(key_of(path));
    const std::lock_guard<Lock> guard(lock_);
    return parts_.read_near(origin, name.console, key_of(name.path), picture, keys, more);
}
void SavedCovers::spoiled(const std::string& origin, const CoverName& name) {
    const std::lock_guard<Lock> guard(lock_);
    parts_.spoiled(origin, name.console, key_of(name.path));
}
SavedCovers::Saved SavedCovers::save(const std::string& origin, const CoverName& name, const std::string& picture, From from) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.save(origin, name.console, key_of(name.path), picture, from == From::Browsing ? 0 : 1);
}

uint64_t SavedCovers::usual_bytes() {
    constexpr uint32_t enough = 100;
    const std::lock_guard<Lock> guard(lock_);
    const Parts::Taken taken = parts_.taken();
    return taken.records < enough ? coverBytes : std::max<uint64_t>(taken.bytes / taken.records * 9 / 8, Parts::sectorBytes);
}

bool SavedCovers::remove_old() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.remove_old();
}
uint64_t SavedCovers::used() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.used();
}
bool SavedCovers::count() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.count();
}
bool SavedCovers::remove_server(const std::string& origin, const std::function<bool()>& goesOn) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.remove_server(origin, goesOn);
}
bool SavedCovers::remove_all(const std::function<bool()>& goesOn) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.remove_all(goesOn);
}
size_t SavedCovers::index_bytes() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.index_bytes();
}

}  // namespace rb
#endif
