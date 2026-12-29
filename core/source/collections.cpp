#include "collections.hpp"

#ifdef RB_PSP
#include "text.hpp"

#include <algorithm>

namespace rb {

namespace {
void sort_by_name(std::vector<Collection>& all) {
    std::ranges::stable_sort(all, [](const Collection& a, const Collection& b) {
        return std::ranges::lexicographical_compare(a.name, b.name, {}, [](char c) { return static_cast<uint8_t>(lower(c)); },
                                                    [](char c) { return static_cast<uint8_t>(lower(c)); });
    });
}
}  // namespace

Collections::Step Collections::next(uint64_t now) const {
    if (now < again_ && again_ <= now + pauseSeconds) return Step::None;  // the clock can have been set
    return !looked_ ? Step::Look : !asked_ && !useless_ ? Step::Ask : Step::None;
}
void Collections::tried(uint64_t now) { again_ = now + pauseSeconds; }

void Collections::looked(std::vector<Collection> found) {
    if (!asked_) {
        sort_by_name(found);
        all_ = std::move(found);
    }
    looked_ = true;
    again_ = 0;
}
void Collections::answered(std::vector<Collection> found) {
    sort_by_name(found);
    all_ = std::move(found);
    looked_ = asked_ = true;
    refused_ = false;
    again_ = 0;
}
void Collections::refuse() {
    all_.clear();
    looked_ = asked_ = refused_ = true;
    again_ = 0;
}
void Collections::ask_again() {
    asked_ = false;
    again_ = 0;
}

std::vector<CollectionId> Collections::gone(const std::vector<Collection>& before, const std::vector<Collection>& now) {
    std::vector<CollectionId> ids;
    for (const Collection& one : before)
        if (std::ranges::none_of(now, [&](const Collection& other) { return other.id == one.id && other.made == one.made; })) ids.push_back(one.id);
    return ids;
}

std::string collections_text(size_t count) { return std::to_string(count) + (count == 1 ? " collection" : " collections"); }

}  // namespace rb
#endif
