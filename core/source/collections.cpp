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
    const auto waits = [&](uint64_t again, uint64_t pause) { return now < again && again <= now + pause; };  // the clock can have been set
    if (unshown_ && !waits(showAgain_, showSeconds)) return Step::Show;
    if ((drop_ || unsaved_) && !waits(saveAgain_, pauseSeconds)) return Step::Save;
    if (waits(again_, pauseSeconds)) return Step::None;
    return !looked_ ? Step::Look : !asked_ && !useless_ ? Step::Ask : Step::None;
}
void Collections::tried(Step step, uint64_t now) {
    if (step == Step::Show) showAgain_ = now + showSeconds;
    else if (step == Step::Save) saveAgain_ = now + pauseSeconds;
    else again_ = now + pauseSeconds;
}

void Collections::looked(std::vector<Collection> found) {
    if (!asked_) {
        sort_by_name(found);
        all_ = std::move(found);
    }
    looked_ = unshown_ = true;
    again_ = showAgain_ = 0;
}
void Collections::answered(std::vector<Collection> found, bool cut) {
    sort_by_name(found);
    all_ = std::move(found);
    cut_ = cut;
    looked_ = asked_ = unshown_ = unsaved_ = true;
    refused_ = false;
    again_ = showAgain_ = saveAgain_ = 0;
}
void Collections::refuse() {
    answered({}, false);
    refused_ = true;
}
bool Collections::lost(CollectionId id, const std::string& made) const {
    if (!asked_) return false;
    const auto same = std::ranges::find(all_, id, &Collection::id);
    return same == all_.end() ? !cut_ : same->made != made;
}
void Collections::saved(bool all) {
    drop_ = false;
    if (all) unsaved_ = false;
}
void Collections::ask_again() {
    asked_ = false;
    again_ = 0;
}
void Collections::begin(bool dropped) {
    clear();
    looked_ = unshown_ = true;
    drop_ = !dropped;
}

std::string collections_text(size_t count) { return std::to_string(count) + (count == 1 ? " collection" : " collections"); }

}  // namespace rb
#endif
