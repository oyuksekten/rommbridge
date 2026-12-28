#include "game_filter.hpp"

#ifdef RB_PSP
#include <algorithm>
#include <utility>

namespace rb {
namespace {

constexpr uint32_t neverKb = UINT32_MAX;
uint32_t to_kb(uint64_t bytes) {
    const uint64_t kb = bytes / 1024 + (bytes % 1024 > 0);
    return static_cast<uint32_t>(std::min<uint64_t>(kb, neverKb - (bytes == LocalFilter::never ? 0 : 1)));
}

// Without what only the pages show.
Rom for_a_look(const Rom& rom) {
    Rom result{};
    result.id = rom.id;
    result.platformSlug = rom.platformSlug;
    result.name = rom.name;
    result.fsName = rom.fsName;
    result.consoleFolder = rom.consoleFolder;
    result.files = rom.files;
    for (RomFile& file : result.files) file.updatedAt = file.sha1 = file.md5 = std::string();
    return result;
}

}  // namespace

std::string filter_text(const GameFilter& filter) {
    std::string text;
    const auto add = [&](const std::string& what) {
        if (!what.empty()) text += (text.empty() ? "" : ", ") + what;
    };
    if (filter.here != GameFilter::Here::Any) add(filter.here == GameFilter::Here::Yes ? "On this PSP" : "Not on this PSP");
    if (filter.fits) add("Fits");
    if (filter.favourites) add("Favourites");
    add(filter.server.genre);
    if (!filter.server.players.empty()) add(filter.server.players + (filter.server.players == "1" ? " player" : " players"));
    add(filter.server.region);
    if (filter.server.favourites) add("Favourites in RomM");
    return text;
}

void LocalFilter::open(int console) {
    if (console == console_) return;
    close_list();
    facts_ = {};
    romsHere_.clear();
    console_ = console;
}

void LocalFilter::choose(GameFilter::Here here, bool fits, std::optional<std::vector<int>> favourites) {
    here_ = here;
    fits_ = fits;
    favourites_ = std::move(favourites);
    looked_.reset();
}

const LocalFilter::Fact* LocalFilter::fact(int id) const {
    const auto found = std::ranges::lower_bound(facts_, id, {}, &Fact::id);
    return found == facts_.end() || found->id != id ? nullptr : &*found;
}
bool LocalFilter::knows(int id) const {
    if (favourites_ && (!looks() || !std::ranges::binary_search(*favourites_, id))) return true;
    const Fact* const known = fact(id);
    return known && !known->again;
}

std::vector<int> LocalFilter::next(size_t most, const std::function<bool(int id)>& from) const {
    std::vector<int> ids;
    for (const int id : all_.ids) {
        if (ids.size() == most) break;
        if (!knows(id) && (!from || from(id))) ids.push_back(id);
    }
    return ids;
}
size_t LocalFilter::looked() const {
    if (!looked_) looked_ = static_cast<size_t>(std::ranges::count_if(all_.ids, [&](int id) { return knows(id); }));
    return *looked_;
}

// What needs memory comes first.
void LocalFilter::add(std::vector<Fact> fresh) {
    std::ranges::stable_sort(fresh, {}, &Fact::id);
    std::vector<Fact> facts;
    facts.reserve(facts_.size() + fresh.size());
    auto old = facts_.begin();
    for (size_t i = 0; i < fresh.size(); ++i) {
        if (i + 1 < fresh.size() && fresh[i + 1].id == fresh[i].id) continue;  // the last one counts
        for (; old != facts_.end() && old->id < fresh[i].id; ++old) facts.push_back(*old);
        if (old != facts_.end() && old->id == fresh[i].id) ++old;
        facts.push_back(fresh[i]);
    }
    facts.insert(facts.end(), old, facts_.end());
    facts_ = std::move(facts);
    looked_.reset();
}

void LocalFilter::found(const std::vector<Found>& games, bool sure) {
    std::vector<Fact> fresh;
    std::vector<int> gone;
    std::map<int, Rom> here;
    for (const Found& one : games) {
        const Fact* const before = fact(one.rom.id);
        // As the dot in the list: a look that wasn't whole takes no game away.
        const bool stays = !sure && !one.here && before && before->here;
        fresh.push_back({one.rom.id, to_kb(one.need), one.here || stays, !sure && !one.here, false, false});
        if (!one.here && !stays) gone.push_back(one.rom.id);
        else if (romsHere_.contains(one.rom.id) || romsHere_.size() + here.size() < mostHere) here[one.rom.id] = for_a_look(one.rom);
    }
    add(std::move(fresh));
    for (const int id : gone) romsHere_.erase(id);
    for (const auto& [id, rom] : here) romsHere_.erase(id);
    romsHere_.merge(here);
}

void LocalFilter::leave_out(const std::vector<int>& ids) {
    std::vector<Fact> fresh;
    for (const int id : ids) fresh.push_back({id, neverKb, false, false, false, true});
    add(std::move(fresh));
    for (const int id : ids) romsHere_.erase(id);
}

void LocalFilter::look_again(const std::vector<int>& ids) {
    looked_.reset();
    for (const int id : ids)
        if (Fact* const known = fact(id)) known->again = true;
}
void LocalFilter::look_again_at_all() {
    looked_.reset();
    for (Fact& known : facts_) known.again = true;
}
void LocalFilter::look_again_at_unsure() {
    looked_.reset();
    for (Fact& known : facts_) known.again = known.again || known.unsure;
}

std::vector<Rom> LocalFilter::games_here() {
    looked_.reset();
    std::vector<Rom> roms;
    for (const auto& [id, rom] : romsHere_) roms.push_back(rom);
    for (Fact& known : facts_)
        if (known.here && !romsHere_.contains(known.id)) known.again = true;
    return roms;
}

bool LocalFilter::matches(int id) const {
    if (favourites_ && !std::ranges::binary_search(*favourites_, id)) return false;
    const Fact* const known = fact(id);
    if (known && known->out) return false;
    if (favourites_ && !looks()) return true;
    if (!known) return false;
    if (here_ != GameFilter::Here::Any && known->here != (here_ == GameFilter::Here::Yes)) return false;
    if (!fits_) return true;
    if (const auto queued = queued_.find(id); queued != queued_.end()) return queued->second;
    return room_ && known->need != neverKb && known->need <= *room_ / 1024;
}

RomOrder LocalFilter::matching(const RomOrder& all) const {
    RomOrder result;
    auto letter = all.letters.begin();
    std::optional<char> begins;
    for (size_t place = 0; place < all.ids.size(); ++place) {
        for (; letter != all.letters.end() && static_cast<size_t>(letter->first) <= place; ++letter) begins = letter->name;
        if (!matches(all.ids[place])) continue;
        if (begins) result.letters.push_back({*begins, static_cast<int>(result.ids.size())});
        begins.reset();
        result.ids.push_back(all.ids[place]);
    }
    return result;
}

}  // namespace rb
#endif
