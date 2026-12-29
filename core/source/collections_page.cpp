#include "collections_page.hpp"

#include "app_text.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace rb {

CollectionsPage::CollectionsPage(std::function<void(const Collection&)> open) : open_(std::move(open)) {
    page_.title = "Collections";
    page_.message = "Loading your collections";
    waiting_ = true;
}

#ifndef RB_PSP
void CollectionsPage::fill(std::vector<Collection> collections, std::optional<CollectionId> chosen, std::string problem) {
    // Home has the favourites.
    std::erase_if(collections, [](const Collection& one) { return one.favourites; });
    std::ranges::stable_sort(collections, {}, [](const Collection& one) { return lower(one.name); });
    std::vector<Row> rows;
    size_t cursor = 0;
    for (const Collection& one : collections) {
        if (chosen == one.id) cursor = rows.size();
        rows.push_back({.text = one.name, .detail = games_text(static_cast<size_t>(one.games)),
                        .note = one.id.smart ? "Smart collection" : ""});
    }
    collections_ = std::move(collections);
    page_.shown = 10;  // below a message
    page_.cursor = cursor;
    page_.message = !problem.empty() ? std::move(problem) : rows.empty() ? "You have no collections yet. Make one in RomM." : "";
    set_rows(page_, std::move(rows));
    move(0);  // brings the cursor's row into view
    waiting_ = false;
}

#else
// They are sorted already. RomM's favourites are one of them here: Home has only those of this PSP.
void CollectionsPage::fill(std::vector<Collection> collections, std::optional<CollectionId> chosen, std::string problem) {
    // One that has got the number of another isn't that one.
    const Collection* const at = !waiting_ && page_.cursor < collections_.size() ? &collections_[page_.cursor] : nullptr;
    if (at) chosen = at->id;
    const auto same = std::ranges::find_if(collections, [&](const Collection& one) { return chosen == one.id && (!at || one.made == at->made); });
    const bool gone = chosen && same == collections.end();
    std::vector<Row> rows;
    rows.reserve(collections.size());
    for (const Collection& one : collections)
        rows.push_back({.text = one.name, .detail = (one.id.smart ? "Smart, " : "") + games_text(static_cast<size_t>(one.games))});
    page_.cursor = gone ? std::min(page_.cursor, rows.empty() ? 0 : rows.size() - 1) : chosen ? static_cast<size_t>(same - collections.begin()) : 0;
    page_.message = !problem.empty() ? std::move(problem) : rows.empty() ? "You have no collections in RomM." : "";
    collections_ = std::move(collections);
    changed_ = !waiting_ && gone && !rows.empty();
    set_rows(page_, std::move(rows));
    waiting_ = false;
}
void CollectionsPage::forget() noexcept {
    collections_.clear();
    page_.rows.clear();
    page_.message.clear();
    page_.cursor = page_.first = 0;
    changed_ = false;
}
void CollectionsPage::move(int by) {
    OwnPage::move(by);
    changed_ = false;
}
#endif

OwnPage::Action CollectionsPage::press(Key key) {
    if (waiting_ || key != Key::Ok || page_.cursor >= collections_.size()) return {};
#ifdef RB_PSP
    if (std::exchange(changed_, false)) return {};
#endif
    return [open = open_, one = collections_[page_.cursor]] { open(one); };
}

}  // namespace rb
